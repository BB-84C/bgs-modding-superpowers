// Native acceptance driver for the Starfield external-mesh reader.
// Synthetic wires are private test fixtures; the optional --mesh path reads a
// frozen sample directly. No JSON/Python array is ever an input to the reader.

#include "bgs_scene/core.hpp"
#include "bgs_scene/starfield_mesh.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

using namespace bgs::scene;
namespace {
size_t checks = 0;
std::string current_case = "startup";

void check(bool condition, const std::string& what) {
    ++checks;
    if (!condition) throw std::runtime_error(current_case + ": " + what);
}

template<class F>
void rejects(std::string_view code, F action) {
    try {
        action();
    } catch (const Error& error) {
        ++checks;
        if (error.code() != code) {
            throw std::runtime_error(current_case + ": wrong typed error, expected " +
                                     std::string(code) + " got " + error.code());
        }
        return;
    }
    throw std::runtime_error(current_case + ": expected typed error " + std::string(code));
}

struct Wire {
    std::vector<uint8_t> bytes;
    void u8(uint8_t value) { bytes.push_back(value); }
    void u16(uint16_t value) { u8(uint8_t(value & 0xff)); u8(uint8_t(value >> 8)); }
    void u32(uint32_t value) { u16(uint16_t(value & 0xffff)); u16(uint16_t(value >> 16)); }
    void i16v(int16_t value) { u16(std::bit_cast<uint16_t>(value)); }
    void f32(float value) { u32(std::bit_cast<uint32_t>(value)); }
};

struct Spec {
    uint32_t version = 2;
    std::vector<uint16_t> indices{0, 1, 2, 0, 0, 1};
    float scale = 1.0f;
    uint32_t weights_per_vertex = 0;
    std::vector<std::array<int16_t, 3>> positions{{{-32768, 0, 32767}}, {{0, 32767, 0}}, {{32767, 0, -32767}}};
    uint32_t uv1_count = 3;
    std::vector<std::array<uint16_t, 2>> uv1{{0x3c00, 0x8000}, {0x3555, 0x3c00}, {0x7bff, 0x0000}};
    uint32_t uv2_count = 0;
    std::vector<std::array<uint16_t, 2>> uv2;
    uint32_t color_count = 0;
    std::vector<uint32_t> colors;
    uint32_t normal_count = 3;
    std::vector<uint32_t> normals{0x40998dffu, 0x4028c5ffu, 0x4007fdffu};
    uint32_t tangent_count = 3;
    std::vector<uint32_t> tangents{0xe63fd5ffu, 0xe31ff1ffu, 0xdff7fdffu};
    uint32_t weights_count = 0;
    std::vector<std::vector<uint16_t>> lods;
    std::vector<std::array<uint32_t, 4>> meshlets;
    std::vector<std::array<float, 6>> culls;
    std::vector<uint8_t> tail;
};

Wire build(const Spec& spec) {
    Wire wire;
    wire.u32(spec.version);
    wire.u32(static_cast<uint32_t>(spec.indices.size()));
    for (uint16_t value : spec.indices) wire.u16(value);
    wire.f32(spec.scale);
    wire.u32(spec.weights_per_vertex);
    wire.u32(static_cast<uint32_t>(spec.positions.size()));
    for (const auto& position : spec.positions) {
        wire.i16v(position[0]);
        wire.i16v(position[1]);
        wire.i16v(position[2]);
    }
    wire.u32(spec.uv1_count);
    for (const auto& uv : spec.uv1) { wire.u16(uv[0]); wire.u16(uv[1]); }
    wire.u32(spec.uv2_count);
    for (const auto& uv : spec.uv2) { wire.u16(uv[0]); wire.u16(uv[1]); }
    wire.u32(spec.color_count);
    for (uint32_t color : spec.colors) wire.u32(color);
    wire.u32(spec.normal_count);
    for (uint32_t normal : spec.normals) wire.u32(normal);
    wire.u32(spec.tangent_count);
    for (uint32_t tangent : spec.tangents) wire.u32(tangent);
    wire.u32(spec.weights_count);
    wire.u32(static_cast<uint32_t>(spec.lods.size()));
    for (const auto& lod : spec.lods) {
        wire.u32(static_cast<uint32_t>(lod.size()));
        for (uint16_t value : lod) wire.u16(value);
    }
    wire.u32(static_cast<uint32_t>(spec.meshlets.size()));
    for (const auto& meshlet : spec.meshlets) {
        wire.u32(meshlet[0]);
        wire.u32(meshlet[1]);
        wire.u32(meshlet[2]);
        wire.u32(meshlet[3]);
    }
    wire.u32(static_cast<uint32_t>(spec.culls.size()));
    for (const auto& cull : spec.culls) {
        for (float value : cull) wire.f32(value);
    }
    wire.bytes.insert(wire.bytes.end(), spec.tail.begin(), spec.tail.end());
    return wire;
}

FileData as_file(const Wire& wire) {
    FileData file;
    file.bytes = wire.bytes;
    file.source.logical_path = "synthetic/external.mesh";
    file.source.physical_path.clear();
    file.source.size = wire.bytes.size();
    file.source.sha256 = sha256(wire.bytes);
    return file;
}

std::vector<uint8_t> read_file(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) throw std::runtime_error("cannot open " + path_to_utf8(path));
    std::vector<uint8_t> bytes;
    char value{};
    while (input.get(value)) bytes.push_back(static_cast<uint8_t>(value));
    if (!input.eof()) throw std::runtime_error("read failed " + path_to_utf8(path));
    return bytes;
}

struct OwnedDirectory {
    std::filesystem::path path;
    ~OwnedDirectory() {
        std::error_code ignored;
        std::filesystem::remove_all(path, ignored);
    }
};

uint32_t bits(float value) { return std::bit_cast<uint32_t>(value); }

std::string join_faces(const std::vector<size_t>& values) {
    std::string text;
    for (size_t value : values) {
        if (!text.empty()) text += ',';
        text += std::to_string(value);
    }
    return text;
}

std::string lower_hex(std::string value) {
    for (char& c : value) {
        if (c >= 'A' && c <= 'F') c = static_cast<char>(c - 'A' + 'a');
    }
    return value;
}

void test_wire(const std::filesystem::path& scratch) {
    current_case = "wire";
    const Wire wire = build(Spec{});
    const auto fixture = scratch / "tiny.mesh";
    {
        std::ofstream output(fixture, std::ios::binary);
        output.write(reinterpret_cast<const char*>(wire.bytes.data()),
                     static_cast<std::streamsize>(wire.bytes.size()));
    }
    const auto disk = read_file(fixture);
    check(disk == wire.bytes, "fixture bytes roundtrip through the owned directory");
    check(disk.size() >= 4 && disk[0] == 2 && disk[1] == 0 && disk[2] == 0 && disk[3] == 0,
          "little-endian version word");

    FileData file = as_file(wire);
    file.source.physical_path = fixture;
    const StarfieldMesh mesh = read_starfield_mesh(file);
    check(mesh.vertices.size() == 3, "three vertices");
    check(mesh.indices.size() == 6, "six source indices");
    check(mesh.uv1_count == 3 && mesh.uv2_count == 0 && mesh.color_count == 0,
          "typed wire attribute counts");
    check(std::bit_cast<uint32_t>(mesh.vertices[0].position.x) == 0xbf800100u,
          "projected position policy");
    check(mesh.vertices[0].position.x == -1.000030517578125f, "q=-32768 source value");
    check(mesh.vertices[0].position.x != -1.0f, "no clamp or signed divisor substitution");
    check(mesh.vertices[1].position.y == 1.0f && mesh.vertices[2].position.x == 1.0f,
          "positive quantized endpoints");
    check(mesh.vertices[0].uv.x == 1.0f && std::signbit(mesh.vertices[0].uv.y),
          "half UV with negative zero retained");
    check(mesh.vertices[1].uv.x == half_to_float(0x3555), "half UV numeric value");
    check(mesh.vertices[2].uv.x == 65504.0f, "finite half maximum");
    check(mesh.indices[3] == 0 && mesh.indices[4] == 0 && mesh.indices[5] == 1,
          "degenerate triangle retained in place");
    check(mesh.source.size == wire.bytes.size() && mesh.source.sha256 == sha256(wire.bytes),
          "native source identity retained");

    const std::string json = starfield_mesh_to_json(mesh).dump();
    check(json.find("\"vertices\":3") != std::string::npos, "JSON vertex count");
    check(json.find("\"indices\":6") != std::string::npos, "JSON index count");
    check(json.find("\"triangles\":2") != std::string::npos, "JSON triangle count");
    check(json.find("\"uv1_half_bits\":[[15360,32768],[13653,15360],[31743,0]]") != std::string::npos,
          "JSON UV half bits");
    check(json.find("\"lods\":[]") != std::string::npos, "JSON empty LOD list");
    check(json.find("\"end\":" + std::to_string(wire.bytes.size())) != std::string::npos,
          "JSON last section closes at EOF");
    check(json.find("\"scope\":\"") != std::string::npos, "JSON scope present");

    const StarfieldMesh again = read_starfield_mesh(file);
    check(starfield_mesh_to_json(again).dump() == json, "typed roundtrip is stable");

    Spec extra;
    extra.uv2_count = 2;
    extra.uv2 = {{0x3c00, 0x0000}, {0x3800, 0x3c00}};
    extra.color_count = 2;
    extra.colors = {0xff00ff00u, 0x11223344u};
    const StarfieldMesh extra_mesh = read_starfield_mesh(as_file(build(extra)));
    check(extra_mesh.uv1_count == 3 && extra_mesh.uv2_count == 2 &&
              extra_mesh.color_count == 2,
          "nonzero UV2 and color counts come from the wire");
}

void test_bounds(const std::filesystem::path&) {
    current_case = "bounds";
    Spec spec;
    spec.uv1 = {{0x3c00, 0x8000}, {0x3555, 0x3c00}, {0x7bff, 0x0000}};
    const StarfieldMesh mesh = read_starfield_mesh(as_file(build(spec)));
    check(bits(mesh.vertices[0].position.x) == 0xbf800100u, "negative boundary float bits");
    check(std::signbit(mesh.vertices[0].uv.y) && bits(mesh.vertices[0].uv.y) == 0x80000000u,
          "negative zero UV float bits");

    Spec scaled;
    scaled.scale = 2.0f;
    const StarfieldMesh scaled_mesh = read_starfield_mesh(as_file(build(scaled)));
    check(scaled_mesh.vertices[0].position.x == -2.00006103515625f,
          "boundary scales with the declared f32 scale");
    check(bits(scaled_mesh.vertices[0].position.x) == 0xc0000100u, "scaled boundary bits");

    const std::string json = starfield_mesh_to_json(mesh).dump();
    const auto normal_xyz = Json(Json::Array{-0.0009775171056389809f, 0.19452589750289917f,
                                             -0.9824047088623047f}).dump();
    const auto tangent_xyz = Json(Json::Array{-0.0009775171056389809f, 0.9804496765136719f,
                                              0.19452589750289917f}).dump();
    check(json.find("\"xyz\":" + normal_xyz) != std::string::npos,
          "packed normal 10:10:10 derivation");
    check(json.find("\"xyz\":" + tangent_xyz) != std::string::npos,
          "packed tangent 10:10:10 derivation");
    check(json.find("\"w_raw\":3") != std::string::npos, "tangent W retained as raw bits");
    check(json.find("\"w_raw\":1") != std::string::npos, "normal W retained as raw bits");
}

void test_errors(const std::filesystem::path&) {
    current_case = "errors";
    {
        Spec spec;
        spec.version = 3;
        rejects("unsupported_version", [&] { (void)read_starfield_mesh(as_file(build(spec))); });
    }
    {
        Spec spec;
        spec.version = 1;
        rejects("unsupported_version", [&] { (void)read_starfield_mesh(as_file(build(spec))); });
    }
    {
        Spec spec;
        spec.indices = {0, 1};
        rejects("malformed_input", [&] { (void)read_starfield_mesh(as_file(build(spec))); });
    }
    {
        Spec spec;
        spec.indices = {0, 1, 3};
        rejects("index_out_of_range", [&] { (void)read_starfield_mesh(as_file(build(spec))); });
    }
    {
        Spec spec;
        spec.uv1_count = 2;
        spec.uv1 = {{0x3c00, 0x0000}, {0x3c00, 0x0000}};
        rejects("malformed_input", [&] { (void)read_starfield_mesh(as_file(build(spec))); });
    }
    {
        Spec spec;
        spec.scale = 0.0f;
        rejects("malformed_input", [&] { (void)read_starfield_mesh(as_file(build(spec))); });
    }
    {
        Spec spec;
        spec.scale = std::numeric_limits<float>::quiet_NaN();
        rejects("malformed_input", [&] { (void)read_starfield_mesh(as_file(build(spec))); });
    }
    {
        Spec spec;
        spec.weights_per_vertex = 1;
        rejects("unsupported_weights", [&] { (void)read_starfield_mesh(as_file(build(spec))); });
    }
    {
        Spec spec;
        spec.weights_count = 1;
        rejects("unsupported_weights", [&] { (void)read_starfield_mesh(as_file(build(spec))); });
    }
    {
        Spec spec;
        spec.positions.clear();
        spec.indices.clear();
        spec.uv1_count = 0;
        spec.uv1.clear();
        spec.normal_count = 0;
        spec.normals.clear();
        spec.tangent_count = 0;
        spec.tangents.clear();
        rejects("malformed_input", [&] { (void)read_starfield_mesh(as_file(build(spec))); });
    }
    {
        Spec spec;
        spec.uv1 = {{0x7c00, 0x0000}, {0x3555, 0x3c00}, {0x7bff, 0x0000}};
        rejects("malformed_input", [&] { (void)read_starfield_mesh(as_file(build(spec))); });
    }
    {
        Wire wire = build(Spec{});
        wire.bytes.resize(wire.bytes.size() - 4);
        rejects("malformed_input", [&] { (void)read_starfield_mesh(as_file(wire)); });
    }
    {
        Spec spec;
        spec.culls = {{1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f}};
        Wire wire = build(spec);
        wire.bytes.resize(wire.bytes.size() - 12);
        rejects("malformed_input", [&] { (void)read_starfield_mesh(as_file(wire)); });
    }
    {
        Spec spec;
        spec.tail = {0x00};
        rejects("malformed_input", [&] { (void)read_starfield_mesh(as_file(build(spec))); });
    }
    {
        Spec spec;
        spec.lods = {{0, 1, 9}};
        rejects("index_out_of_range", [&] { (void)read_starfield_mesh(as_file(build(spec))); });
    }
    {
        Spec spec;
        spec.lods.resize(65);
        rejects("resource_limit", [&] { (void)read_starfield_mesh(as_file(build(spec))); });
    }
}

void test_lod_parts(const std::filesystem::path&) {
    current_case = "lod";
    Spec spec;
    spec.lods = {{0, 1, 2}, {0, 1, 2}};
    spec.meshlets = {{96, 0, 56, 0}, {32, 3, 7, 56}};
    spec.culls = {{0.5f, -1.0f, 2.0f, 0.25f, 0.5f, 0.75f}};
    const StarfieldMesh mesh = read_starfield_mesh(as_file(build(spec)));
    const std::string json = starfield_mesh_to_json(mesh).dump();
    check(json.find("\"lods\":[[0,1,2],[0,1,2]]") != std::string::npos, "LOD lists retained");
    check(json.find("\"meshlets\":28") == std::string::npos, "no fixture count leak");
    check(json.find("\"meshlet_count\":") == std::string::npos, "count naming is attribute_counts");
    check(json.find("\"meshlets\":2") != std::string::npos, "meshlet count retained");
    check(json.find("\"prim_count\":7") != std::string::npos, "meshlet prim count raw word");
    check(json.find("\"prim_offset\":56") != std::string::npos, "meshlet prim offset raw word");
    check(json.find("\"center\":[0.5,-1,2]") != std::string::npos, "cull finite center");
    check(json.find("\"expand\":[0.25,0.5,0.75]") != std::string::npos, "cull finite expand");

    Spec nonfinite;
    const float infinity = std::numeric_limits<float>::infinity();
    nonfinite.culls = {{infinity, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f}};
    const StarfieldMesh cull_mesh = read_starfield_mesh(as_file(build(nonfinite)));
    const std::string cull_json = starfield_mesh_to_json(cull_mesh).dump();
    check(cull_json.find("\"derived\":\"omitted-nonfinite\"") != std::string::npos,
          "nonfinite cull derivation is omitted without losing raw bits");
    check(cull_json.find("\"raw_u32\":[2139095040,0,0,1065353216,1065353216,1065353216]") !=
              std::string::npos,
          "cull raw u32 bits retained");
}

void run_real(const std::filesystem::path& mesh_path, const std::filesystem::path& work_root,
              std::string_view expected_sha) {
    current_case = "real";
    const auto bytes = read_file(mesh_path);
    check(bytes.size() == 49176, "frozen sample size");
    FileData file;
    file.bytes = bytes;
    file.source.logical_path = "frozen/external.mesh";
    file.source.physical_path = mesh_path;
    file.source.size = bytes.size();
    file.source.sha256 = sha256(bytes);
    if (!expected_sha.empty()) {
        check(lower_hex(file.source.sha256) == lower_hex(std::string(expected_sha)),
              "frozen sample source SHA-256");
    }
    const StarfieldMesh mesh = read_starfield_mesh(file);
    check(mesh.vertices.size() == 2083, "all 2083 positions and UV1 values");
    check(mesh.indices.size() == 5253, "all 5253 source indices");
    check(mesh.uv1_count == 2083 && mesh.uv2_count == 0 && mesh.color_count == 0,
          "real typed attribute counts");
    check(mesh.indices.size() / 3 == 1751, "1751 triangles retained");
    check(bits(mesh.vertices[0].position.x) == 0x00000000u &&
              bits(mesh.vertices[0].position.y) == 0x3da32146u &&
              bits(mesh.vertices[0].position.z) == 0xb9a00140u,
          "first projected position bits");
    check(mesh.vertices[0].uv.x == 1.0f && mesh.vertices[0].uv.y == 0.1337890625f,
          "first UV1 numeric value");
    const uint16_t expected_indices[12] = {0, 1, 2, 2073, 2074, 2075, 2076, 2077, 3, 4, 5, 6};
    for (size_t i = 0; i < 12; ++i) {
        check(mesh.indices[i] == expected_indices[i], "source index order retained");
    }
    std::vector<size_t> zero_area;
    const size_t faces = mesh.indices.size() / 3;
    for (size_t face = 0; face < faces; ++face) {
        const auto& a = mesh.vertices[mesh.indices[face * 3]];
        const auto& b = mesh.vertices[mesh.indices[face * 3 + 1]];
        const auto& c = mesh.vertices[mesh.indices[face * 3 + 2]];
        const double ux = double(b.position.x) - a.position.x;
        const double uy = double(b.position.y) - a.position.y;
        const double uz = double(b.position.z) - a.position.z;
        const double vx = double(c.position.x) - a.position.x;
        const double vy = double(c.position.y) - a.position.y;
        const double vz = double(c.position.z) - a.position.z;
        const double cx = uy * vz - uz * vy;
        const double cy = uz * vx - ux * vz;
        const double cz = ux * vy - uy * vx;
        if (cx == 0.0 && cy == 0.0 && cz == 0.0) zero_area.push_back(face);
    }
    check(zero_area == std::vector<size_t>{0, 1},
          "f32-policy zero-area faces, got [" + join_faces(zero_area) + "]");
    // The research projection identifies five source-collinear faces [0,1,3,4,5].
    // They must survive with their exact source index triples; f32 storage can
    // leave three of them with a nonzero (but below-quantization) cross product.
    const std::array<size_t, 5> documented{{0, 1, 3, 4, 5}};
    const std::array<std::array<uint32_t, 3>, 5> collinear{{
        {{0, 1, 2}}, {{2073, 2074, 2075}}, {{4, 5, 6}}, {{2078, 2079, 2080}}, {{7, 8, 9}}}};
    for (size_t i = 0; i < collinear.size(); ++i) {
        const size_t face = documented[i];
        check(mesh.indices[face * 3] == collinear[i][0] &&
                  mesh.indices[face * 3 + 1] == collinear[i][1] &&
                  mesh.indices[face * 3 + 2] == collinear[i][2],
              "source-collinear face retained at documented position");
    }

    const std::string json = starfield_mesh_to_json(mesh).dump();
    check(json.find("\"sha256\":\"" + file.source.sha256 + "\"") != std::string::npos,
          "source SHA-256 in output");
    check(json.find("\"lods\":[]") != std::string::npos, "sample has no source LOD lists");
    check(json.find("\"meshlets\":28") != std::string::npos, "28 meshlets retained");
    check(json.find("\"cull\":28") != std::string::npos, "28 cull entries retained");
    check(json.find("\"vert_count\":96") != std::string::npos &&
              json.find("\"prim_count\":56") != std::string::npos &&
              json.find("\"prim_offset\":392") != std::string::npos,
          "meshlet words retained");
    check(json.find("\"end\":49176") != std::string::npos, "last section closes at EOF");
    check(json.find("\"weights_u16\":[]") != std::string::npos, "no weight entries");
    check(json.find("\"uv2_half_bits\":[]") != std::string::npos, "no UV2 entries");
    check(json.find("\"colors_u32\":[]") != std::string::npos, "no color entries");

    const auto report_directory = work_root / "native";
    std::filesystem::create_directories(report_directory);
    const auto report = report_directory / "real-report.json";
    {
        std::ofstream output(report, std::ios::binary);
        output << json << '\n';
        if (!output) throw std::runtime_error("cannot write native report");
    }
    check(std::filesystem::is_regular_file(report), "native report written");
    check(read_file(report).size() == json.size() + 1, "native report bytes readable");
}

struct Arguments {
    std::filesystem::path work_root;
    std::filesystem::path mesh;
    std::string expected_sha;
    std::string only_case;
};

Arguments parse(int argc, char** argv) {
    Arguments args;
    for (int i = 1; i < argc; ++i) {
        const std::string_view flag = argv[i];
        const auto value = [&]() -> std::string {
            if (i + 1 >= argc) throw std::runtime_error("missing value for " + std::string(flag));
            return argv[++i];
        };
        if (flag == "--work-root") args.work_root = path_from_utf8(value());
        else if (flag == "--mesh") args.mesh = path_from_utf8(value());
        else if (flag == "--expected-sha") args.expected_sha = value();
        else if (flag == "--case") args.only_case = value();
        else throw std::runtime_error("unknown argument " + std::string(flag));
    }
    if (args.work_root.empty()) throw std::runtime_error("--work-root is required");
    if (!args.work_root.is_absolute() || !args.work_root.has_parent_path()) {
        throw std::runtime_error("work root must be an existing absolute owned directory");
    }
    if (!std::filesystem::is_directory(args.work_root)) {
        throw std::runtime_error("work root does not exist");
    }
    return args;
}
} // namespace

int main(int argc, char** argv) {
    try {
        const Arguments args = parse(argc, argv);
        const auto token = unique_token();
        OwnedDirectory scratch{args.work_root / ("scratch-" + token)};
        std::filesystem::create_directories(scratch.path);
        const bool all = args.only_case.empty();
        if (all || args.only_case == "wire") test_wire(scratch.path);
        if (all || args.only_case == "bounds") test_bounds(scratch.path);
        if (all || args.only_case == "errors") test_errors(scratch.path);
        if (all || args.only_case == "lod") test_lod_parts(scratch.path);
        const bool real = !args.mesh.empty();
        if (real) run_real(args.mesh, args.work_root, args.expected_sha);
        std::cout << "{\"ok\":true,\"checks\":" << checks << ",\"real\":" << (real ? "true" : "false")
                  << "}\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL " << error.what() << '\n';
        return 1;
    }
}
