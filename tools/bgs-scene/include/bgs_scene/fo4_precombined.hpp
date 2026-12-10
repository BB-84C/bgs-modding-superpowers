#pragma once
#include "bgs_scene/fo4_csg.hpp"
#include "bgs_scene/asset.hpp"
#include <array>

namespace bgs::scene {
inline constexpr uint64_t fo4_psg_desc_20=0x0001b00000430205ULL;
inline constexpr uint64_t fo4_psg_desc_24=0x0003b00005430206ULL;
inline constexpr size_t fo4_psg_stride(uint64_t desc){
    return desc==fo4_psg_desc_20?20:desc==fo4_psg_desc_24?24:0;
}
struct Fo4SharedBand { uint32_t index_start{},triangle_count{}; bool operator==(const Fo4SharedBand&) const=default; };
struct Fo4SharedLocator {
    uint32_t filename_hash{},psg_offset{},vertices{},triangles{};
    uint64_t vertex_desc{};
    std::array<Fo4SharedBand,3> bands;
    bool operator==(const Fo4SharedLocator&) const=default;
};
struct Fo4SharedInstance {
    uint32_t shape_block{},extra_block{};
    size_t combined_source_offset{};
    Fo4SharedLocator geometry;
    std::array<float,9> rotation;
    Vec3 translation,bounding_sphere_center;
    float scale{},palette_scale{},bounding_sphere_radius{};
    // Supplemental evidence on the newly qualified pairs only, not render flags.
    std::array<uint32_t,2> packed_flags_raw{};
    bool has_packed_flags_raw{};
    bool has_descriptor_source{};
    bool ordinary_shape{};
    uint32_t descriptor_ordinal{};
    size_t locator_source_offset{}, object_data_source_offset{};
};
// Parse only the stock BS130 shared geometry graph. Does not open the CSG or a material.
struct Fo4PhysicsPayloadBoundary {
    uint32_t owner{}, collision{}, system{};
    size_t offset{}, bytes{};
    std::string sha256;
};
struct Fo4PrecombinedExcludedPhysics {
    uint32_t metadata_block{}, branch_block{};
    std::vector<Fo4PhysicsPayloadBoundary> payloads;
};
std::vector<Fo4SharedInstance> read_fo4_precombined_locators(const FileData&,Fo4PrecombinedExcludedPhysics* excluded=nullptr);
// Callers may override either count/byte ceiling; these do not change any other qualification.
struct Fo4PrecombinedBudget {
    static constexpr uint64_t absolute_windows=16, absolute_psg_bytes=320*1024;
    uint64_t max_windows=8, max_psg_bytes=256*1024;
    // Throws invalid_arguments on zero or a value above its absolute ceiling.
    void validate() const;
};
// Resolve all locators against the one explicit stream; no partial JSON is returned on failure.
Json inspect_fo4_precombined(const FileData&,std::istream&,const std::filesystem::path& csg_path,
                             Fo4PrecombinedBudget budget={});
}
