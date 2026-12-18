// Real BS100 parser + export path. No installed data, file IO or GPU required.
#define main classic_fixture_main
#include "classic_asset_tests.cpp"
#undef main
#include "bgs_scene/lit_export_view.hpp"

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
