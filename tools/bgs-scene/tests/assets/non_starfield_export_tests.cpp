// Real BS100 parser + export path. No installed data, file IO or GPU required.
#define main classic_fixture_main
#include "classic_asset_tests.cpp"
#undef main
#include "bgs_scene/lit_export_view.hpp"

namespace {
const std::string env_path="textures/synthetic/test.dds";
LitExportScene environment(Fixture f,const Wire* cube,uint32_t flags,uint32_t type=1) {
    f.blocks[2].patch(f.blocks[2].at["subtype"],type);
    f.blocks[2].patch(f.blocks[2].at["flags1"],flags|0x80000000u);
    if(type==1)f.blocks[2].f(0.625f);
    Wire slots;slots.u32(9);
    for(unsigned i=0;i<9;i++)slots.text(i==0?"textures/synthetic/classic.dds":i==4?env_path:"");
    f.blocks[3]=slots;f.rebuild();Memory provider(f);
    if(cube)provider.put(env_path,*cube);
    for(auto& [path,file]:provider.files)file->source.physical_path=path_from_utf8(path);
    const LitModelSpec model{"env","meshes/classic.nif",0};const LitInstanceSpec place{"i","env",{}};
    return load_non_starfield_lit_scene_for_export(provider,"skyrim-ng",std::span(&model,1),std::span(&place,1),{},
        LitExportLoadPolicy{1ULL<<30,1024,1024,1024,1ULL<<30});
}
void environment_controls(const Fixture& f) {
    Wire cube=dds();cube.patch(20,16);cube.patch(84,0x35545844);cube.patch(112,0xfe00);cube.b.resize(128);
    for(uint8_t i=0;i<6;++i)cube.b.insert(cube.b.end(),32,i); // two 16-byte mips per face
    const auto exported=environment(f,&cube,0x81);
    check(exported.scene.required_files.size()==3,"flagged BS100 slot 4 must retain the real cube source");
    const auto& surf=exported.scene.models.front().asset->base.surfaces.front();
    check(surf.environment_cube&&surf.material.tes5_environment&&surf.material.tes5_environment->specular_enabled&&
          surf.material.tes5_environment->scale==0.625f&&surf.material.tes5_specular->glossiness==31.5f,
          "independent specular flag and authored scale/glossiness");
    for(size_t i=0;i<6;++i) {
        const auto& view=*surf.environment_cube->at(i);
        check(view.file==surf.environment_cube->front()->file&&view.mips.size()==2&&view.mips[0].offset==128+i*32&&
              view.mips[1].offset==144+i*32&&view.file->bytes.at(view.mips[1].offset)==i,"absolute face-major mip offsets");
    }
    check(!environment(f,&cube,0x80).scene.models.front().asset->base.surfaces.front().material.tes5_environment->specular_enabled,
          "environment mapping does not imply specular enabled");
    auto degraded=[&](const Wire* bytes) {
        const auto out=environment(f,bytes,0x81);
        const auto& asset=out.scene.models.front().asset->base;
        check(!asset.surfaces.front().environment_cube&&!asset.surfaces.front().material.tes5_environment&&
              asset.surfaces.front().diffuse&&std::any_of(asset.unconsumed_features.begin(),asset.unconsumed_features.end(),
                  [](const auto& s){return s.starts_with("environment_unavailable:");}),"bad optional cube keeps the base surface with evidence");
    };
    degraded(nullptr);auto invalid=cube;invalid.patch(112,0xfa00);degraded(&invalid);
    invalid=cube;invalid.b.pop_back();degraded(&invalid);invalid=cube;invalid.u8(0);degraded(&invalid);
    check(environment(f,&cube,1).scene.provider_reads==2,"a populated slot alone cannot enable an environment map");
    check(environment(f,&cube,0x81,0).scene.provider_reads==2,"a default subtype has no authored environment scale");
}
}
int main() {
    try {
        Fixture small;
        auto& tri=small.blocks[1];
        tri.patch(tri.at["vertices"]+2*28+4,std::bit_cast<uint32_t>(1.25f));
        for(unsigned i=0;i<3;++i) {
            const auto v=tri.at["vertices"]+i*28;
            tri.patch(v+12,std::bit_cast<uint32_t>(1.f));
            tri.patch(v+20,0x8080ff80);tri.patch(v+24,0x80ff8080);
        }
        small.rebuild();
        environment_controls(small);
        Fixture big=small;
        // A valid two-draw NIF, larger in both input and geometry bytes.
        auto& root=big.blocks[0];root.patch(root.at["child"]-4,2);
        root.patch(root.at["effects"],4);root.u32(0);
        big.blocks.push_back(small.blocks[1]);big.types.push_back(1);big.rebuild();
        Memory provider(small);provider.put("meshes/big.nif",big.nif);
        for(auto& [path,file]:provider.files)file->source.physical_path=path_from_utf8(path);
        const std::vector<LitModelSpec> models{{"small","meshes/classic.nif",0},{"big","meshes/big.nif",0}};
        const std::vector<LitInstanceSpec> instances{{"a","small",{}},{"b","big",{}}};
        LitExportLoadPolicy policy{1ULL<<30,1024,1024,1024,1ULL<<30};
        LitSceneLimits limits;
        auto load=[&] {return load_non_starfield_lit_scene_for_export(provider,"skyrim-se-classic",models,instances,limits,policy);};
        const auto full=load();
        check(full.scene.models.size()==2&&full.scene.draw_sources.size()==3,"both control models are drawable");
        const auto& retained=*full.scene.models[0].asset->export_retention;
        limits.max_unique_geometry_bytes=full.scene.unique_geometry_bytes-1;
        auto reduced=load();
        check(reduced.scene.models.size()==1&&reduced.scene.instances.size()==1&&reduced.scene.skipped.size()==1&&
              reduced.scene.skipped[0].starts_with("meshes/big.nif:resource_limit:"),"only the over-budget model is dropped");
        check(reduced.stats.max_object_input_bytes==retained.input_bytes&&reduced.stats.max_object_geometry_bytes==retained.geometry_bytes,
              "a rejected object cannot raise retained object maxima");
        check(reduced.scene.unique_input_bytes==full.scene.unique_input_bytes&&reduced.stats.max_source_file_bytes==big.nif.b.size(),
              "every actual loaded file remains charged, even if its model was skipped");
        ++reduced.stats.max_object_input_bytes;
        rejects("invalid_lit_binding",[&]{(void)make_lit_export_view(reduced);});
        for(bool single_cap:{false,true}) {
            limits=LitSceneLimits{};
            if(single_cap)policy.max_source_file_bytes=small.nif.b.size();
            else limits.max_unique_input_bytes=full.scene.unique_input_bytes-1;
            const auto bounded=load();
            check(bounded.scene.skipped.size()==1&&bounded.scene.skipped.front().starts_with("meshes/big.nif:resource_limit:")&&
                  bounded.scene.instances.size()==1,"refuse the larger file at either the scene or the source cap");
            check(bounded.stats.max_source_file_bytes==small.nif.b.size()&&bounded.scene.unique_input_bytes==retained.input_bytes&&
                  bounded.scene.required_files.size()==2,"rejected file contributes neither source peak nor aggregate bytes");
        }
        std::cout<<"PASS "<<checks<<" retained model checks\n";return 0;
    } catch(const Error& e) {std::cerr<<e.code()<<": "<<e.what()<<" "<<e.context().dump()<<'\n';return 1;}
      catch(const std::exception& e) {std::cerr<<e.what()<<'\n';return 1;}
}
