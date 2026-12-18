#pragma once
#include "bgs_scene/starfield_material.hpp"
#include <array>
#include <map>
#include <set>
#include <optional>
#include <variant>
#include <functional>

namespace bgs::scene::sfmat {
inline constexpr size_t max_selected = 256, max_depth = 48, max_events = 4096;
inline constexpr std::string_view object_info = "BSComponentDB2::DBFileIndex::ObjectInfo";
inline constexpr std::string_view component_info = "BSComponentDB2::DBFileIndex::ComponentInfo";
inline constexpr std::string_view edge_info = "BSComponentDB2::DBFileIndex::EdgeInfo";
inline constexpr std::string_view directory_component = "BSBind::DirectoryComponent";
inline constexpr std::string_view directory_type = "BSBind::Directory";
// Selected-consumer retention budgets, not claims about the CDB format limits.
inline constexpr size_t max_directory_event_bytes = 64*1024, max_directory_replay_bytes = 4*1024*1024;
using Identity = std::array<uint32_t, 3>;
struct Chunk { std::string tag; size_t offset{}, size{}, ordinal{}; size_t payload() const { return offset+8; } size_t end() const { return payload()+size; } };
struct Field { std::string name; uint32_t name_ref{}, type_ref{}; uint16_t native_offset{}, native_size{}; size_t offset{}; };
struct Class { std::string name; uint32_t ref{}, version{}; uint16_t flags{}; size_t offset{}; std::vector<Field> fields; };
struct List { size_t ordinal{}, offset{}, count{}, stride{}; std::string name; };
struct Object { size_t offset{}, edge_offset{}; uint32_t base{}, raw_base{}, parent{}, first_child{}, next{}; uint8_t stride{}, has_data{}; Identity identity{}, parent_identity{}; };
struct Event { size_t ordinal{}, component_index{}, row_offset{}, epoch{}; uint32_t db{}, key{}, ref{}; std::string name; bool ignored{}; std::vector<size_t> auxiliary; bool operator==(const Event&) const = default; };
struct Database {
    const FileData& input; std::vector<Chunk> chunks; std::map<uint32_t,std::string> strings;
    std::map<std::string,Class,std::less<>> classes; std::vector<List> lists;
    std::vector<Object> objects; size_t paired{}, unpaired{}, epochs{}, ignored_edges{},allocation_ordinal{};
    explicit Database(const FileData&);
    uint64_t integer(size_t offset, size_t width, size_t end) const;
    std::string hex(size_t offset, size_t count) const;
    std::string resolve(uint32_t) const;
    bool has(uint32_t db) const { return db && db<objects.size() && objects[db].offset; }
    std::vector<uint32_t> chain(uint32_t) const;
    std::string type(uint32_t) const;
    void add_bases(uint32_t, std::set<uint32_t>&) const;
    std::vector<uint32_t> subtree(uint32_t) const;
    std::vector<Event> events(const std::set<uint32_t>&);
    // Reference traversal; also preserves error ordering on structurally invalid event streams.
    std::vector<Event> scan_events(const std::set<uint32_t>&);
    // Enable only for repeated material queries against this immutable CDB.
    void index_material_identities();
    uint32_t material_identity_target(const Identity&) const;
private:
    std::optional<std::vector<uint32_t>> material_identities;
    // The file/ordinal/epoch admission bounds fit all wire offsets into 32 bits.
    struct IndexedEvent { uint32_t ordinal, component_index, row_offset, epoch, db, key, ref, auxiliary; };
    std::vector<IndexedEvent> event_index;
    bool index_attempted{}, index_valid{};
    void build_event_index();
};
struct Origin { uint32_t db{}; size_t ordinal{}, offset{}; std::string path; };
struct Copy { uint32_t db{}, from{}, new_base{}; std::optional<size_t> ordinal; };
struct History { Origin origin; std::optional<Origin> previous; std::vector<Copy> prior_inheritance; bool diff{}; };
struct EmptyControllerData {
    uint32_t target_type_ref{}, list_element_type_ref{}, mapping_count{};
    uint8_t random_offset{};
    size_t list_ordinal{};
};
struct Value {
    uint32_t ref{}; std::string name, kind, state="raw-zero", bytes, c_string, nonfinite;
    uint64_t bits{}; size_t width{}; bool trailing_nul{};
    std::variant<uint64_t,int64_t,double,bool,std::string> scalar{uint64_t(0)};
    std::vector<std::shared_ptr<Value>> children;
    std::optional<Origin> origin; std::vector<Copy> inheritance; std::vector<History> history;
    // Immutable shared raw provenance. No typed Directory fields/scalar/default.
    std::shared_ptr<const Json> opaque_directory;
    // Mutually exclusive specialized payloads; neither uses ordinary scalar output.
    std::optional<EmptyControllerData> empty_controller;
    std::optional<Copy> controller_default_reset;
};
using Node = std::shared_ptr<Value>;
struct ControllerReset {
    Copy copy;
    std::string class_name;
    uint16_t slot{};
    size_t component_index{};
    Node source_value, default_value;
};
struct Token {
    size_t offset{}, width{}, ordinal{}; uint64_t bits{};
    std::string label, path, encoding, bytes;
};
struct Decoded { Event event; Node value; std::vector<Token> tokens; };
struct Component {
    std::string name; uint16_t slot{}; Node value; std::vector<size_t> ordinals;
    // A structural placeholder, NOT raw-zero/constructor/default typed data.
    bool payload_skipped{};
};
struct State { uint32_t allocation_base{}, native_base{}; std::vector<Component> components; };
enum class PayloadDisposition { source_ignored, consumer_skipped, typed, directory_opaque };
enum class ReplayProfile { strict, empty_controller_static_v1, empty_controller_static_v2, export_color_fallback };
struct DirectoryEvent { Event event; Node value; };
struct Replay {
    std::map<uint32_t,State> states; std::vector<Decoded> events; std::vector<Copy> copies; std::vector<Event> skipped_payload_events;
    std::vector<DirectoryEvent> directory_events;
    std::map<size_t,PayloadDisposition> dispositions;
    std::vector<ControllerReset> controller_resets;
};
struct Link { uint32_t source{}, raw_target{}, target{}; uint16_t slot{}; std::string name,role,required,actual,status; Node value; };
struct Graph { std::vector<Link> links; std::set<uint32_t> visited,needed; };
Identity resource_id(std::string_view);
uint32_t find_material_target(const Database&,std::string_view normalized_logical);
int source_enum(std::string_view);
Node clone(const Node&);
Decoded decode(const Database&, const Event&, const Node&);
Decoded decode_empty_controller_static(const Database&,const Event&,const Node&);
Json empty_controller_event_json(const Database&,const Decoded&);
Decoded decode_empty_controller_diff_static_v2(const Database&,const Event&,const Node& effective_basis);
Json empty_controller_diff_event_json_v2(const Database&,const Decoded&);
Json controller_reset_json(const Database&,const ControllerReset&);
Json payload_event_context(const Database&,const Event&);
Node qualify_directory_metadata(const Database&,const Event&,const Node&,size_t& retained_bytes);
Json directory_event_json(const Database&,const DirectoryEvent&);
using PayloadPolicy = std::function<bool(const Event&)>;
// Empty policy keeps the original full inspector replay. A selective consumer
// may skip decoding only AFTER source base-copy/component-insertion effects.
Replay replay(const Database&,const std::set<uint32_t>&,const std::vector<Event>&,const PayloadPolicy& = {},
    ReplayProfile = ReplayProfile::strict);
Graph graph(const Database&,const Replay&,uint32_t);
Json value_json(const Database&, const Node&, size_t depth=0);
Json origin_json(const std::optional<Origin>&);
Json copy_json(const Copy&);
Json graph_json(const Graph&);
Json derived_json(const Database&,const Replay&,const Graph&);
size_t retained_units(const Node&,size_t depth=0);
std::string texture_path(std::string_view);
uint32_t packed_color(const std::array<float,4>&);
inline void check(bool ok, std::string_view code, std::string_view message) {
    if (!ok) throw Error(std::string(code),std::string(message));
}
}
