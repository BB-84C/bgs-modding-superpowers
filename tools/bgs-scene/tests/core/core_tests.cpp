#include "bgs_scene/asset.hpp"
#include "bgs_scene/render.hpp"

#include <windows.h>
#include <winioctl.h>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>

using namespace bgs::scene;
namespace {
void check(bool condition, const char* description) {
    if (!condition) throw std::runtime_error(description);
}
template<class F> void rejects(F action, std::string_view code) {
    try { action(); } catch (const Error& e) {
        check(e.code() == code, "wrong typed error"); return;
    }
    throw std::runtime_error("expected typed rejection");
}
void json_tests() {
    Json j = Json::object();
    j["quote"] = "\"\\\b\f\n\r\t\x01";
    j["unicode"] = "材料/é/星";
    j["values"] = Json::Array{nullptr, true, -7, UINT64_MAX, 1.25};
    check(j.dump().find("\\u0001") != std::string::npos, "control escaping");
    check(j.dump().find("材料/é/星") != std::string::npos, "UTF-8 roundtrip");
    check(Json::Object{{"a", 1}} == Json::Object{{"a", 1}}, "value equality");
    check(Json(UINT64_MAX).dump() == "18446744073709551615", "uint64 precision");
    check(Json::array().dump() == "[]", "empty array");
    rejects([] { (void)Json(std::numeric_limits<double>::quiet_NaN()); }, "invalid_arguments");
    rejects([] { (void)Json(std::numeric_limits<double>::infinity()); }, "invalid_arguments");
    for (const std::string text : {std::string("\xc0\xaf"), std::string("\xed\xa0\x80"),
            std::string("\xf4\x90\x80\x80"), std::string("\xe2\x82"), std::string("\x80")}) {
        rejects([&] { (void)Json(text); }, "invalid_arguments");
    }
    rejects([] { Json x = Json::object(); x[std::string("\xff")] = 1; }, "invalid_arguments");
    rejects([] { Json x = 1; x.push_back(2); }, "invalid_arguments");
    Json nested = 0;
    for (int i = 0; i < 140; ++i) nested = Json::Array{nested};
    rejects([&] { (void)nested.dump(); }, "resource_limit");
    std::cout << j.dump() << '\n';
}
void reader_tests() {
    const std::vector<uint8_t> data{0x34,0x12,0,0,0x80,0x3f,0,0x3c};
    Reader r(data, "fixture");
    check(r.u16() == 0x1234, "little-endian integer");
    check(r.f32() == 1.0f && r.f16() == 1.0f, "float decoding");
    rejects([&] { r.skip(1); }, "malformed_input");
    rejects([&] { r.seek(SIZE_MAX); }, "malformed_input");
    rejects([&] { (void)r.bytes(SIZE_MAX); }, "malformed_input");
    rejects([] { (void)checked_multiply(SIZE_MAX, 2, "count"); }, "resource_limit");
    check(checked_multiply(0, SIZE_MAX, "count") == 0, "zero count");
    check(half_to_float(0x3c00) == 1 && half_to_float(0xc000) == -2, "normal half");
    check(half_to_float(1) == std::ldexp(1.0f,-24), "subnormal half");
    check(std::signbit(half_to_float(0x8000)), "negative zero half");
    check(std::isinf(half_to_float(0x7c00)) && std::isnan(half_to_float(0x7e00)), "special half");
    const std::vector<uint8_t> abc{'a','b','c'};
    check(sha256(abc) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", "SHA-256 abc");
    check(sha256({}) == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855", "SHA-256 empty");
    const std::vector<uint8_t> bad_count{255,255,255,127};
    Reader counted(bad_count, "oversized-string");
    rejects([&] { (void)counted.sized_string(16); }, "resource_limit");
    Reader truncated(bad_count, "truncated-string");
    rejects([&] { (void)truncated.string(5); }, "malformed_input");
}
void math_tests() {
    const Mat4 default_matrix;
    check(default_matrix.m == identity_matrix().m, "default identity");
    const std::array<float,9> rotation{0,-1,0, 1,0,0, 0,0,1};
    const auto local = make_nif_transform({10,20,30}, rotation, 2);
    const auto p = transform_point(local, {1,0,0});
    check(p.x == 10 && p.y == 22 && p.z == 30, "T R S order");
    const auto parent = make_nif_transform({100,0,0}, {1,0,0,0,1,0,0,0,1}, 3);
    const auto world = transform_point(multiply(parent,local), {1,0,0});
    check(world.x == 130 && world.y == 66 && world.z == 90, "parent local order");
    Aabb box;
    expand_bounds(box, p); expand_bounds(box, {-1,2,3});
    check(box.valid && box.min.x == -1 && box.max.z == 30, "bounds expansion");
    rejects([] { (void)make_nif_transform({}, {1,0,0,0,1,0,0,0,1}, NAN); }, "malformed_input");
}
void path_tests() {
    check(normalize_logical_path("Meshes\\TEST.nif") == "meshes/test.nif", "logical normalization");
    check(normalize_authored_material_path("C:\\author\\Data\\Materials\\TEST.bgsm") == "materials/test.bgsm", "authored material extraction");
    for (const char* text : {"", "../a", "a/../b", "/absolute", "C:/a", "//host/share", "a:b", "a/./b", "a//b", "a/", "CON.txt", "a/NUL", "a. /b", "a?b", "a/b."}) {
        rejects([&] { (void)normalize_logical_path(text); }, "unsafe_path");
    }
    rejects([] { (void)normalize_authored_material_path("C:/author/not-materials/a.bgsm"); }, "unsafe_path");
    rejects([] { (void)normalize_authored_material_path("C:/author/materials/../a.bgsm"); }, "unsafe_path");
    const auto text = std::string("材料-é-星");
    check(wide_to_utf8(utf8_to_wide(text)) == text, "Windows unicode conversion");
    rejects([] { (void)utf8_to_wide("\xff"); }, "invalid_arguments");
    rejects([] { (void)wide_to_utf8(std::wstring(1,static_cast<wchar_t>(0xd800))); }, "invalid_arguments");
}
void disk_tests(const std::filesystem::path& work) {
    // work is supplied by the caller; only this invocation's new child is owned.
    const auto child = work / path_from_utf8("core-" + unique_token());
    check(std::filesystem::create_directory(child), "owned child creation");
    struct Cleanup { std::filesystem::path p; ~Cleanup() { std::error_code ec; std::filesystem::remove_all(p,ec); } } cleanup{child};
    const auto root = child / path_from_utf8("输入-星");
    std::filesystem::create_directories(root / "meshes");
    { std::ofstream f(root / "meshes" / path_from_utf8("材料.bin"), std::ios::binary); f << "abc"; }
    FrozenRootProvider provider(root);
    auto file = provider.read("meshes/材料.bin");
    check(file->source.size == 3 && file->bytes == std::vector<uint8_t>({'a','b','c'}), "frozen read");
    check(file->source.sha256 == sha256(file->bytes), "frozen source hash");
    check(path_is_within(file->source.physical_path, root), "physical containment");
    rejects([&] { (void)provider.read("../escape"); }, "unsafe_path");
    rejects([&] { (void)provider.read("missing.bin"); }, "missing_asset");
    rejects([&] { FrozenRootProvider small(root, 2); (void)small.read("meshes/材料.bin"); }, "resource_limit");
    const auto old = child / "old";
    std::filesystem::create_directory(old);
    { std::ofstream f(old / "keep"); f << "old contents"; }
    const std::vector<std::filesystem::path> protected_roots{root};
    rejects([&] { OwnedOutput output(std::filesystem::path{}, protected_roots); }, "unsafe_path");
    rejects([&] { OwnedOutput output(work.root_path(), protected_roots); }, "unsafe_path");
    rejects([&] { OwnedOutput output(old, protected_roots); }, "output_exists");
    rejects([&] { OwnedOutput output(root / "result", protected_roots); }, "unsafe_path");
    rejects([&] { OwnedOutput output(child, protected_roots); }, "unsafe_path");
    const auto unpublished = child / "unpublished";
    std::filesystem::path stage;
    { OwnedOutput output(unpublished, protected_roots); stage = output.staging_path();
      rejects([&] { (void)output.file_path("../escape"); }, "unsafe_path");
      std::ofstream(output.file_path("partial")) << "partial"; }
    check(!std::filesystem::exists(stage) && !std::filesystem::exists(unpublished), "failure cleanup");
    const auto published = child / "published";
    { OwnedOutput output(published, protected_roots); std::ofstream(output.file_path("result")) << "complete"; output.publish(); }
    check(std::filesystem::exists(published / "result"), "new directory publication");
    // A competing destination after staging must survive, without replacement.
    { OwnedOutput output(child / "race", protected_roots); std::filesystem::create_directory(child / "race");
      std::ofstream(child / "race" / "keep") << "winner";
      rejects([&] { output.publish(); }, "output_exists"); }
    std::string old_contents; { std::ifstream f(old / "keep"); std::getline(f,old_contents); }
    check(old_contents == "old contents", "old contents unchanged");
    std::string winner; { std::ifstream f(child / "race" / "keep"); std::getline(f,winner); }
    check(winner == "winner", "publication race preserves winner");
    check(provider.read("meshes/材料.bin")->bytes == file->bytes, "input remains unchanged");
    // Real directory symlink test when Windows grants this capability.
    std::error_code ec;
    std::filesystem::create_directory_symlink(old, root / "escape", ec);
    if (!ec) rejects([&] { (void)provider.read("escape/keep"); }, "unsafe_path");
    else std::cout << "symlink creation unavailable: " << ec.value() << '\n';
    check(!path_is_within(child / "input-extra", child / "input"), "component containment");
}

// Fixture setup deliberately uses extended Win32 paths independently of the
// production provider. A setup failure is NOT the missing-file regression red.
std::filesystem::path fixture_api_path(const std::filesystem::path& path) {
    auto preferred = path;
    preferred.make_preferred(); // Extended Win32 namespaces do not translate '/'.
    auto text = preferred.native();
    check(preferred.is_absolute(), "long-path fixture requires absolute owned work root");
    check(text.find(L'/') == std::wstring::npos, "fixture namespace retains a generic separator");
    if (text.starts_with(L"\\\\?\\")) return preferred;
    if (text.starts_with(L"\\\\")) return std::filesystem::path(L"\\\\?\\UNC\\" + text.substr(2));
    return std::filesystem::path(L"\\\\?\\" + text);
}
void fixture_write(const std::filesystem::path& path, std::string_view bytes) {
    std::filesystem::create_directories(fixture_api_path(path.parent_path()));
    HANDLE h = CreateFileW(fixture_api_path(path).c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    check(h != INVALID_HANDLE_VALUE, "long-path fixture file creation failed");
    DWORD written{};
    const bool ok = WriteFile(h,bytes.data(),static_cast<DWORD>(bytes.size()),&written,nullptr) != FALSE;
    CloseHandle(h);
    check(ok && written == bytes.size(), "long-path fixture write failed");
}
std::string fixture_read(const std::filesystem::path& path) {
    HANDLE h = CreateFileW(fixture_api_path(path).c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    check(h != INVALID_HANDLE_VALUE, "long-path fixture independent open failed");
    char buffer[128]{}; DWORD got{};
    const bool ok = ReadFile(h,buffer,sizeof(buffer),&got,nullptr) != FALSE;
    CloseHandle(h);
    check(ok, "long-path fixture independent read failed");
    return std::string(buffer,got);
}
struct FixtureJunction {
    std::filesystem::path path;
    FixtureJunction(const std::filesystem::path& link, const std::filesystem::path& target) : path(link) {
        // Directory junctions need no symlink privilege on the supported NTFS
        // test volume. Failure is explicit, never a silently skipped guard.
        auto preferred = target;
        preferred.make_preferred(); // NT substitute/print names carry no Win32 '/' translation.
        const auto substitute = L"\\??\\" + preferred.native();
        const auto print = preferred.native();
        const auto sub_bytes = substitute.size()*sizeof(wchar_t);
        const auto print_bytes = print.size()*sizeof(wchar_t);
        std::vector<uint8_t> data(16 + sub_bytes + 2 + print_bytes + 2);
        check(data.size() < 16384, "junction test data too long");
        const DWORD tag = IO_REPARSE_TAG_MOUNT_POINT;
        std::memcpy(data.data(),&tag,4);
        auto word = [&](size_t offset, size_t value) {
            const auto small = static_cast<uint16_t>(value); std::memcpy(data.data()+offset,&small,2);
        };
        word(4,data.size()-8); word(8,0); word(10,sub_bytes);
        word(12,sub_bytes+2); word(14,print_bytes);
        std::memcpy(data.data()+16,substitute.data(),sub_bytes);
        std::memcpy(data.data()+16+sub_bytes+2,print.data(),print_bytes);
        check(CreateDirectoryW(fixture_api_path(path).c_str(),nullptr) != FALSE, "junction fixture directory creation failed");
        HANDLE h = CreateFileW(fixture_api_path(path).c_str(),GENERIC_WRITE,0,nullptr,OPEN_EXISTING,
            FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
        if (h == INVALID_HANDLE_VALUE) {
            RemoveDirectoryW(fixture_api_path(path).c_str());
            throw std::runtime_error("junction fixture handle failed");
        }
        DWORD returned{};
        const bool ok = DeviceIoControl(h,FSCTL_SET_REPARSE_POINT,data.data(),static_cast<DWORD>(data.size()),nullptr,0,&returned,nullptr) != FALSE;
        CloseHandle(h);
        if (!ok) {
            RemoveDirectoryW(fixture_api_path(path).c_str());
            throw std::runtime_error("junction fixture setup failed");
        }
    }
    ~FixtureJunction() { RemoveDirectoryW(fixture_api_path(path).c_str()); }
};
void longpath_tests(const std::filesystem::path& work) {
    namespace fs = std::filesystem;
    const auto child = work / path_from_utf8("longpath-" + unique_token());
    check(CreateDirectoryW(fixture_api_path(child).c_str(),nullptr) != FALSE, "owned long-path child creation failed");
    struct Cleanup {
        fs::path path;
        ~Cleanup() { std::error_code ec; fs::remove_all(fixture_api_path(path),ec); }
    } cleanup{child};
    const auto root = child / path_from_utf8("source-输入-É");
    std::string logical = "Meshes";
    while ((root / path_from_utf8(logical)).native().size() < 450) logical += "/long-source-component-目录";
    logical += "/材料-É.BIN";
    const auto resource = root / path_from_utf8(logical);
    auto deep_root = child / path_from_utf8("深根-É");
    while (deep_root.native().size() < 430) deep_root /= path_from_utf8("deep-root-component-目录");
    const auto deep_file = deep_root / path_from_utf8("材料-é.BIN");
    fixture_write(resource,"abc"); fixture_write(deep_file,"abc");
    const auto resource_bytes = fixture_read(resource), root_file_bytes = fixture_read(deep_file);
    check(resource_bytes == "abc" && root_file_bytes == "abc", "existing long-path fixture bytes differ");
    const auto resource_hash = sha256(std::vector<uint8_t>(resource_bytes.begin(),resource_bytes.end()));
    const auto root_file_hash = sha256(std::vector<uint8_t>(root_file_bytes.begin(),root_file_bytes.end()));
    check(resource_hash == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad" && root_file_hash == resource_hash,
        "independently opened fixture hash mismatch");
    check(resource.native().size() > 400 && deep_root.native().size() > 400, "fixture did not exceed MAX_PATH");
    std::cout << "LONGPATH_FIXTURE_READY " << Json(Json::Object{
        {"existing_file_verified",true},{"resource_characters",resource.native().size()},
        {"root_characters",deep_root.native().size()},{"sha256",resource_hash},{"root_file_sha256",root_file_hash}}).dump() << '\n' << std::flush;
    auto read_with_evidence = [](ResourceProvider& provider, std::string_view name) {
        try { return provider.read(name); }
        catch (const Error& e) { std::cerr << "LONGPATH_READ_ERROR " << e.code() << '\n'; throw; }
    };
    FrozenRootProvider shallow_provider(root);
    const auto a = read_with_evidence(shallow_provider,logical);
    FrozenRootProvider deep_provider(deep_root);
    const auto b = read_with_evidence(deep_provider,"材料-é.bin");
    FrozenRootProvider prefixed_provider(fixture_api_path(deep_root));
    const auto c = read_with_evidence(prefixed_provider,"材料-é.BIN");
    check(a->bytes == b->bytes && b->bytes == c->bytes && a->source.sha256 == b->source.sha256 && b->source.sha256 == c->source.sha256,
        "deep root/resource or namespace variant changed content/hash");
    check(a->source.sha256 == resource_hash && b->source.sha256 == root_file_hash, "provider hash differs from independent fixture open");
    check(a->source.logical_path == normalize_logical_path(logical), "long logical ASCII case normalization");
    check(path_is_within(a->source.physical_path,root) && path_is_within(b->source.physical_path,deep_root), "long physical containment");
    check(path_is_within(b->source.physical_path,fixture_api_path(deep_root)) &&
          path_is_within(fixture_api_path(deep_file),deep_root), "extended/ordinary namespace containment mismatch");
    check(path_is_within(fixture_api_path(deep_root),deep_root) && path_is_within(deep_root,fixture_api_path(deep_root)), "namespace identity mismatch");
    auto case_root = deep_root.native();
    for (auto& ch : case_root) { if (ch >= L'a' && ch <= L'z') ch -= L'a'-L'A'; if (ch == L'É') ch = L'é'; }
    check(path_is_within(b->source.physical_path,fs::path(case_root)), "ordinal Unicode/case containment changed");
    check(!path_is_within(child / "outside",fixture_api_path(deep_root)), "outside root accepted");
    check(!path_is_within(fs::path(deep_root.native()+L"-sibling") / "x",fixture_api_path(deep_root)), "prefix sibling accepted");
    for (const char* unsafe : {"../outside/sentinel", "C:/projects/Data/materials/x.bgsm", "a:stream", "\\\\?\\GLOBALROOT\\x", "\\\\.\\pipe\\x", "\\??\\x"})
        rejects([&] { (void)deep_provider.read(unsafe); },"unsafe_path");
    rejects([&] { (void)deep_provider.read("missing.bin"); },"missing_asset");
    rejects([&] { FrozenRootProvider device(path_from_utf8("\\\\?\\GLOBALROOT\\Device\\HarddiskVolume1")); },"unsafe_path");
    rejects([&] { FrozenRootProvider device(path_from_utf8("\\\\.\\pipe\\not-a-resource")); },"unsafe_path");
    check(normalize_authored_material_path("C:/projects/private/Data/Materials/Leaf.bgsm") == "materials/leaf.bgsm", "authored path virtualization changed");
    const auto outside = child / "outside";
    fixture_write(outside / "sentinel","untouched");
    {
        FixtureJunction link(deep_root / "outside-link",outside);
        rejects([&] { (void)deep_provider.read("outside-link/sentinel"); },"unsafe_path");
        rejects([&] { FrozenRootProvider linked(deep_root / "outside-link"); },"unsafe_path");
        rejects([&] { FrozenRootProvider linked(fixture_api_path(deep_root / "outside-link")); },"unsafe_path");
        rejects([&] { FrozenRootProvider linked(deep_root / "outside-link" / ".."); },"unsafe_path");
    }
    const auto old = child / "old-output";
    fixture_write(old / "keep","old contents");
    const std::vector<fs::path> protected_roots{deep_root,root};
    rejects([&] { OwnedOutput output(old,protected_roots); },"output_exists");
    rejects([&] { OwnedOutput output(root / "result",protected_roots); },"unsafe_path");
    check(fixture_read(old / "keep") == "old contents" && fixture_read(outside / "sentinel") == "untouched", "negative guard modified old/outside contents");
    check(fixture_read(resource) == "abc" && fixture_read(deep_file) == "abc", "source fixture was modified");
    std::cout << "LONGPATH_GUARDS_PASSED namespace/case/reparse/outside/old-output\n";
}
}
int wmain(int argc, wchar_t** argv) {
    try {
        if (argc < 3 || std::wstring_view(argv[1]) != L"--work-root") throw std::runtime_error("explicit --work-root required");
        const std::filesystem::path work(argv[2]);
        if (!work.is_absolute() || work == work.root_path() || !std::filesystem::is_directory(work)) throw std::runtime_error("existing non-root work directory required");
        std::wstring_view selected;
        if (argc != 3) {
            check(argc == 5 && std::wstring_view(argv[3]) == L"--case", "unknown option");
            selected = argv[4];
            check(selected == L"json" || selected == L"reader" || selected == L"math" || selected == L"path" || selected == L"disk" || selected == L"longpath", "unknown case");
        }
        if (selected.empty() || selected == L"json") json_tests();
        if (selected.empty() || selected == L"reader") reader_tests();
        if (selected.empty() || selected == L"math") math_tests();
        if (selected.empty() || selected == L"path") path_tests();
        if (selected.empty() || selected == L"disk") disk_tests(work);
        if (selected.empty() || selected == L"longpath") longpath_tests(work);
        std::cout << "core assertions passed\n"; return 0;
    } catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
