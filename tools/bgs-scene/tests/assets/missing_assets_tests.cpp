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
void classic_dependencies() {
    struct ClassicMemory final:ResourceProvider {
        std::map<std::string,std::shared_ptr<const FileData>,std::less<>> files;
        std::shared_ptr<const FileData> read(std::string_view p) override {
            auto it=files.find(p);check(it!=files.end(),"classic scan only reads present NIF/material bytes");return it->second;
        }
        std::string scope() const override{return "memory";}
    } p;
    NifBuilder b;b.bs=130;
    b.strings={"Materials\\Synthetic\\shell.BGSM","materials/synthetic/absent.bgsm","materials/synthetic/fog.bgem","unbound/ignore.dds"};
    for(unsigned i=0;i<2;++i) {Wire shader;shader.u32(0);shader.append(net(i));b.add("BSLightingShaderProperty",std::move(shader));}
    b.add("BSEffectShaderProperty",net(2));
    Wire set;set.u32(2);Wire::text(set,"Synthetic\\inline_d.dds");Wire::text(set,"textures/synthetic/shared_n.dds");b.add("BSShaderTextureSet",set);
    const auto built=b.build();
    // Diagnostic fixture writes Starfield export-string fields; BS130 has
    // exactly four empty one-byte fields. Adjust only those header bytes.
    Wire nif=built;
    constexpr size_t export_at=std::string_view("Gamebryo File Format, Version 20.2.0.7\n").size()+17;
    nif.bytes.erase(nif.bytes.begin()+export_at,nif.bytes.begin()+export_at+7);
    nif.bytes.insert(nif.bytes.begin()+export_at,4,uint8_t{0});
    const auto nif_path=std::string("meshes/synthetic/batch.nif");
    p.files.emplace(nif_path,std::make_shared<FileData>(file(nif)));
    auto add_mat=[&](std::string path,std::string_view magic,unsigned slots,std::initializer_list<std::string_view> paths) {
        Wire wire;wire.raw(magic);wire.u32(2);wire.bytes.resize(63,0);
        unsigned n=0;for(auto s:paths){auto value=std::string(s);value+='\0';Wire::text(wire,value);++n;}
        while(n++<slots)wire.u32(0);
        auto data=std::make_shared<FileData>();data->source.logical_path=path;data->bytes=std::move(wire.bytes);
        p.files.emplace(std::move(path),std::move(data));
    };
    add_mat("materials/synthetic/shell.bgsm","BGSM",9,{"Synthetic/shell d.dds","synthetic/shared_n.dds","synthetic/shell_s.dds"});
    add_mat("materials/synthetic/fog.bgem","BGEM",5,{"textures/synthetic/fog_d.dds"});
    const std::vector<LitModelSpec> models{{"a",nif_path,0},{"b","meshes/synthetic/missing.nif",0}};
    auto r=collect_classic_missing_assets(p,"fallout4",models,{},[&](std::string_view path){return p.files.contains(path);});
    check(!r.complete&&r.data["missing_assets"]==Json::Array{"materials/synthetic/absent.bgsm","meshes/synthetic/missing.nif",
        "textures/synthetic/fog_d.dds","textures/synthetic/inline_d.dds","textures/synthetic/shared_n.dds",
        "textures/synthetic/shell d.dds","textures/synthetic/shell_s.dds"},"FO4 one pass with actual BGSM, BGEM and embedded texture slots");
    check(r.data["skipped"]==Json::array(),"fixture material headers qualify");
    // FaceGeom's flat nodes omit the race rig rotations. A frozen root with the
    // head but without this separately bound NIF produces a sideways face.
    add_mat("materials/synthetic/absent.bgsm","BGSM",9,{});
    Fo4FaceGen face;
    face.skeleton="meshes/synthetic/race skeleton.nif";
    face.base="textures/synthetic/race-base.dds";
    face.lut="textures/synthetic/hair-lut.dds";
    auto actor=collect_classic_missing_assets(p,"fallout4",std::span(models.data(),1),{},
        [&](std::string_view path){return path!=face.skeleton && path!=face.base && path!=face.lut;},
        {{nif_path,face}});
    check(!actor.complete&&actor.data["missing_assets"]==Json::Array{face.skeleton,face.lut,face.base},
          "The FO4 scan includes the externally bound race skeleton, base and LUT");
    auto restored=collect_classic_missing_assets(p,"fallout4",std::span(models.data(),1),{},
        [](std::string_view){return true;},{{nif_path,face}});
    check(restored.complete && restored.data["model_assets"][nif_path].dump().find(face.skeleton)!=std::string::npos,
          "Keep the restored skeleton in the model's byte inventory");
    check(r.data["missing_details"].dump().find("\"material\":\"materials/synthetic/shell.bgsm\"")!=std::string::npos,
          "FO4 texture reports its actual material");
}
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
            "meshes/synthetic/missing.nif","textures/tests/blender-mask.dds","textures/tests/detail-mask.dds",
            "textures/tests/l0 color.dds","textures/tests/l0-normal.dds","textures/tests/l0-rough.dds",
            "textures/tests/l1-normal.dds","textures/tests/l1-rough.dds"};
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
        const Json::Array frozen{
            "geometries/synthetic/a.mesh","geometries/synthetic/b.mesh","meshes/synthetic/batch.nif",
            "textures/tests/blender-mask.dds","textures/tests/detail-mask.dds",
            "textures/tests/l0 color.dds","textures/tests/l0-normal.dds","textures/tests/l0-rough.dds",
            "textures/tests/l1-normal.dds","textures/tests/l1-rough.dds"};
        const auto& frozen_actual=r.data["model_assets"]["meshes/synthetic/batch.nif"];
        if(frozen_actual!=Json(frozen))std::cerr<<frozen_actual.dump()<<'\n';
        check(frozen_actual==Json(frozen),
            "Frozen inventory names both layers, their masks, both meshes and the NIF, even with no misses");
        r=collect_starfield_missing_assets(provider,nullptr,std::span(models.data(),1),{},std::nullopt,
            [](std::string_view){return true;},"materials/base.cdb");
        check(!r.complete&&r.data["missing_assets"]==Json::Array{"materials/base.cdb"},"Explicit missing CDB is a material dependency");
        r=collect_starfield_missing_assets(provider,&cdb,std::span(models.data(),1),{},std::nullopt,
            [](std::string_view p){return p!="meshes/rig.nif";},{},{{"meshes/synthetic/batch.nif","meshes/rig.nif"}});
        check(!r.complete&&r.data["missing_assets"]==Json::Array{"meshes/rig.nif"},
            "An explicitly bound race skeleton is a dependency, not an extra model");
        // CDB shape of the MAST metal trims and floor. Neither has a colour DDS;
        // these controls exercise the real NIF -> cached CDB dependency walk.
        for(uint32_t mask:{0x207u,0x30u,0x130u})for(bool active:{false,true}) {
            const bool trim=mask!=0x207u;
            lit_fixture::LitTiny decal;decal.decal_settings(mask,trim?std::nullopt:std::optional{.15f},active);
            decal.path(0,"");
            if(trim)decal.path(1,"tests/trim_normal.dds");
            else decal.replacement_value(0,true,{.73f,.71f,.71f,1.f});
            decal.path(2,trim?"tests/trim_opacity.dds":"tests/floor_opacity.dds");
            const auto bytes=decal.build();
            auto report=collect_starfield_missing_assets(provider,&bytes,std::span(models.data(),1),{},std::nullopt,
                [](std::string_view path){return !path.ends_with("_opacity.dds");});
            const std::string logical=trim?"textures/tests/trim_opacity.dds":"textures/tests/floor_opacity.dds";
            check(report.complete==!active,"Enabled MAST decals must freeze their separate opacity page");
            if(active)check(report.data["missing_assets"]==Json::Array{logical},"Wrong opacity dependency");
            const StarfieldLitMaterialRequest req{std::string(lit_fixture::query),lit_fixture::context()};
            std::shared_ptr<sfmat::Database> db;
            const auto projected=detail::project_starfield_object_surface_materials_cached(bytes,std::span(&req,1),db);
            const auto& info=std::get<StarfieldLitMaterial>(projected.at(0)).decal;
            check(bool(info)==active,"Disabled decal must not opt into blending");
            if(active)check(info->write_mask==mask&&info->normal_only()==trim&&
                info->overall_alpha==(trim?1.f:.15f)&&info->opacity_path==logical,"MAST projected channel/alpha/opacity mismatch");
        }
        classic_dependencies();
        std::cout<<"PASS "<<checks<<" dependency checks\n";return 0;
    } catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
