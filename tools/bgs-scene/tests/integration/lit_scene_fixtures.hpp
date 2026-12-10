#pragma once
#include "bgs_scene/lit_scene.hpp"
#include <stdexcept>

// Shared, header-only typed fixtures for the scene CPU target's A/B test TUs.
// No object-loader double, main(), global state, native IO or renderer lives here.
// B may include this header but should not edit it. Its additional test TU exposes
// the global function void run_lit_scene_view_tests(), called by A's main().
namespace bgs::scene::lit_scene_fixtures {
inline void require(bool condition,const char* message) {
    if(!condition)throw std::runtime_error(message);
}
inline std::shared_ptr<FileData> memory_file(std::string logical,uint8_t tag=1,size_t bytes=1) {
    auto file=std::make_shared<FileData>();file->bytes.assign(bytes,tag);
    // Relative evidence path only. Neither fixture nor provider opens this path.
    file->source={logical,path_from_utf8("memory/"+logical),file->bytes.size(),sha256(file->bytes)};
    return file;
}
inline Mat4 source_world() {
    // A nonidentity serialized root: T(100,-20,7)*Rz(90 degrees)*S(2).
    // Exact coefficients make missing/double/reversed root tests discriminating.
    Mat4 world;world.m={0,-2,0,100, 2,0,0,-20, 0,0,2,7, 0,0,0,1};return world;
}
inline Mat4 placement() {
    // T(10,30,-4)*Rx(90 degrees)*S(3), does not commute with source_world().
    Mat4 world;world.m={3,0,0,10, 0,0,-3,30, 0,3,0,-4, 0,0,0,1};return world;
}
inline LitAsset make_asset(std::string logical_nif="meshes/fixture.nif",uint32_t surface_count=1,
                          uint32_t first_block=4,float color=.25f) {
    LitAsset asset;asset.base.game="starfield";
    asset.base.nif=memory_file(std::move(logical_nif))->source;
    const auto cdb=memory_file("materials/fixture.cdb");
    asset.base.required_files={asset.base.nif,cdb->source};
    for(uint32_t i=0;i<surface_count;++i) {
        Surface surface;surface.block_index=first_block+i;surface.name="part"+std::to_string(i);
        surface.world=source_world();
        surface.vertices={{{0,0,0},{0,0}},{{1,0,0},{1,0}},{{0,1,0},{0,1}}};
        surface.indices={0,1,2};
        LitSurfaceInputs inputs;
        inputs.frames={{{0,0,1},{1,0,0},1},{{0,0,1},{1,0,0},-1},{{0,0,1},{1,0,0},1}};
        inputs.material.base.source=cdb->source;
        inputs.material.bindings[0]={LitBindingKind::authored_constant,"",{color,color,color,1},Json{}};
        inputs.material.bindings[1]={LitBindingKind::reference_default,"",{0,0,1,1},Json{}};
        inputs.material.bindings[2]={LitBindingKind::reference_default,"",{.5f,.5f,.5f,1},Json{}};
        inputs.material.bindings[3]={LitBindingKind::reference_default,"",{0,0,0,1},Json{}};
        inputs.material.bindings[4]={LitBindingKind::reference_default,"",{1,1,1,1},Json{}};
        surface.material=inputs.material.base;
        for(const auto& vertex:surface.vertices)
            expand_bounds(asset.base.world_bounds,transform_point(surface.world,vertex.position));
        asset.base.surfaces.push_back(std::move(surface));asset.inputs.push_back(std::move(inputs));
    }
    return asset;
}
} // namespace bgs::scene::lit_scene_fixtures
