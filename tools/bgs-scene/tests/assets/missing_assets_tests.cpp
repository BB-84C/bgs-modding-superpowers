// Reuse the diagnostic NIF wire writer and the material CDB fixture; no parser doubles.
#define main diagnostic_geometry_fixture_main
#include "../starfield_mesh/diagnostic_geometry_tests.cpp"
#undef main
#include "../starfield_material/two_layer_fixture.hpp"
#include "bgs_scene/missing_assets.hpp"
#include <set>

namespace {
struct Memory final:ResourceProvider {
    std::shared_ptr<const FileData> nif;
    unsigned reads{};
    std::shared_ptr<const FileData> read(std::string_view name) override {
        ++reads;
        check(name=="meshes/synthetic/batch.nif","Only an available NIF may be read");
        return nif;
    }
    std::string scope() const override {return "fixture";}
};
}
int main() {
    try {
        NifBuilder b;b.bs=175;
        b.strings={"Root","A","B",std::string(lit_fixture::query)};
        b.add("NiNode",node(0,{1,2}));
        auto a=geom(1);a.patch("shader",3);b.add("BSGeometry",a);
        auto mesh_b=geom(2,"geometries/synthetic/b.mesh");mesh_b.patch("shader",3);b.add("BSGeometry",mesh_b);
        b.add("BSLightingShaderProperty",net(3));
        two_layer_fixture::TwoLayerTiny graph;
        graph.path(0,"tests/l0 color.dds");
        const auto cdb=graph.build();
        Memory provider;provider.nif=std::make_shared<FileData>(file(b.build()));
        const std::vector<LitModelSpec> models{{"a","meshes/synthetic/batch.nif",0},{"b","meshes/synthetic/missing.nif",0}};
        const std::set<std::string_view> expected{"geometries/synthetic/a.mesh","geometries/synthetic/b.mesh",
            "meshes/synthetic/missing.nif","textures/tests/l0 color.dds","textures/tests/l0-normal.dds",
            "textures/tests/l0-rough.dds","textures/tests/l1-normal.dds","textures/tests/l1-rough.dds",
            "textures/tests/blender-mask.dds","textures/tests/detail-mask.dds"};
        auto r=collect_starfield_missing_assets(provider,&cdb,models,{},std::nullopt,
            [](std::string_view path){return path=="meshes/synthetic/batch.nif";});
        Json::Array paths;for(auto path:expected)paths.emplace_back(path);
        if(r.data["missing_assets"]!=Json(paths))std::cerr<<r.data.dump()<<'\n';
        check(!r.complete&&r.data["missing_assets"]==Json(paths),"Collect NIF, both meshes and all CDB textures in one pass (including spaces)");
        check(provider.reads==1,"Missing meshes and textures are presence-only");
        check(r.data["missing_details"].dump().find(lit_fixture::query)!=std::string::npos,"Texture evidence links its material");
        check(r.data["skipped"]==Json::array(),"Supported material was discovered without mesh bytes");
        r=collect_starfield_missing_assets(provider,&cdb,std::span(models.data(),1),{},std::nullopt,
            [](std::string_view){return true;});
        check(r.complete&&r.data["missing_assets"]==Json::array(),"Complete scan does not require reading mesh or texture payloads");
        check(r.data["model_assets"]["meshes/synthetic/batch.nif"]==Json::Array{
            "geometries/synthetic/a.mesh","geometries/synthetic/b.mesh","meshes/synthetic/batch.nif",
            "textures/tests/l0 color.dds","textures/tests/l0-normal.dds","textures/tests/l0-rough.dds"},
            "Frozen inventory names the exact present union including its NIF, even when nothing is missing");
        r=collect_starfield_missing_assets(provider,nullptr,std::span(models.data(),1),{},std::nullopt,
            [](std::string_view){return true;},"materials/base.cdb");
        check(!r.complete&&r.data["missing_assets"]==Json::Array{"materials/base.cdb"},"Explicit missing CDB is a material dependency");
        std::cout<<"PASS "<<checks<<" dependency checks\n";return 0;
    } catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
