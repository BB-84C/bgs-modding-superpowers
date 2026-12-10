#pragma once

#include "bgs_scene/core.hpp"
#include <array>

namespace bgs::scene {
inline constexpr uint32_t starfield_graph_no_ref = 0xffffffffu;
struct StarfieldGraphRange { uint64_t offset{}, bytes{}; };
struct StarfieldGraphString {
    uint32_t index{};
    uint64_t length_offset{}, content_offset{};
    std::vector<uint8_t> raw;
    bool valid_utf8{};
};
struct StarfieldGraphBlock {
    uint32_t index{};
    std::string type;
    StarfieldGraphRange range;
};
enum class StarfieldGraphObjectKind { NiNode, BSGeometry };
struct StarfieldGraphObject {
    uint32_t block{};
    StarfieldGraphObjectKind kind{};
    uint32_t name_index{starfield_graph_no_ref};
    std::vector<uint32_t> extra_refs;
    uint32_t controller{starfield_graph_no_ref};
    uint32_t flags{};
    std::array<uint32_t, 13> local_transform_bits{};
    uint32_t collision{starfield_graph_no_ref};
    // File order and null sentinels are preserved; never native pointers.
    std::vector<uint32_t> child_slots;
    StarfieldGraphRange prefix, opaque_tail;
};
struct StarfieldGraphIntegerExtra {
    uint32_t block{}, name_index{starfield_graph_no_ref}, value{};
    StarfieldGraphRange range;
};
struct StarfieldRawGraph {
    SourceFile source;
    uint32_t file_version{}, endian{}, user{}, bs_version{};
    std::vector<StarfieldGraphString> strings;
    std::vector<StarfieldGraphBlock> blocks;
    std::vector<uint32_t> footer_roots;
    std::vector<StarfieldGraphObject> objects;
    std::vector<StarfieldGraphIntegerExtra> integer_extras;
    StarfieldGraphRange export_data_sf_range;
    std::vector<uint8_t> export_data_sf;
};
// BS173/175 structural/prefix projection only. No material/mesh IO, world
// composition, serialized Fade layout, or rendering qualification.
StarfieldRawGraph read_starfield_raw_graph(const FileData& nif);
Json starfield_raw_graph_to_json(const StarfieldRawGraph& graph);
} // namespace bgs::scene
