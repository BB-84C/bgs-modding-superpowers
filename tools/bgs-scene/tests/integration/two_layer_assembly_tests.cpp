// Actual retained-object/assembly/serializer TUs, isolated typed module doubles.
// E2: core+limits, lit_assembly_support.cpp, starfield_lit.cpp,
// lit_assembly_internal.cpp, starfield_lit_object.cpp. NEVER link real CDB/mesh/DDS.
#define BGS_SCENE_OBJECT_TEST_NO_MAIN
#include "lit_object_tests.cpp"
#include "../../src/assets/lit_assembly_internal.hpp"

namespace {
constexpr std::array<const char*,7> two_files{"textures/l0c.dds","textures/l0n.dds","textures/l0r.dds",
    "textures/l1n.dds","textures/l1r.dds","textures/bmask.dds","textures/dmask.dds"};
OpaqueTwoLayerProjection projected_two(const FileData& cdb) {
    OpaqueTwoLayerProjection p;p.raster.source=cdb.source;p.raster.metadata=Json::Object{{"raw_raster",7}};
    p.evidence=Json::Object{{"typed_source_sentinel","owned-two-layer"}};
    for(auto& layer:p.layers) {
        layer.bindings[1].constant={0,0,1,1};layer.bindings[4].constant={1,0,0,1};
        layer.evidence=Json::Object{{"source_and_constructor","kept"}};
    }
    p.layers[0].bindings[0]={LitBindingKind::texture,two_files[0],{},Json{}};
    p.layers[0].bindings[1]={LitBindingKind::texture,two_files[1],{},Json{}};
    p.layers[0].bindings[2]={LitBindingKind::texture,two_files[2],{},Json{}};
    p.layers[1].bindings[0]={LitBindingKind::authored_constant,"",{.2f,.3f,.4f,1},Json::Object{{"enabled_source",true}}};
    p.layers[1].bindings[1]={LitBindingKind::texture,two_files[3],{},Json{}};
    p.layers[1].bindings[2]={LitBindingKind::texture,two_files[4],{},Json{}};
    p.layers[1].uv.source_channel=2;p.layers[1].uv.coordinates=PbrUvSet::second;
    p.layers[1].uv.scale={.5f,2};p.layers[1].uv.offset={.25f,-.5f};p.layers[1].uv.address=PbrAddressMode::clamp;
    p.blender.use_vertex_mask=true;p.blender.use_detail_mask=true;p.detail_enabled=true;
    p.blender_mask.purpose=ScalarMaskPurpose::blender;p.blender_mask.kind=ScalarMaskKind::texture;
    p.blender_mask.logical_path=two_files[5];p.blender_mask.uv.source_channel=0;p.blender_mask.uv.scale={2,2};
    p.detail_mask.purpose=ScalarMaskPurpose::global_detail;p.detail_mask.kind=ScalarMaskKind::texture;
    p.detail_mask.logical_path=two_files[6];p.detail_mask.uv.source_channel=3;p.detail_mask.uv.coordinates=PbrUvSet::second;
    p.detail_mask.uv.scale={4,4};p.detail_mask.uv.offset={-.25f,.25f};p.detail_mask.uv.address=PbrAddressMode::clamp;
    return p;
}
void install_two_projection(std::function<void(OpaqueTwoLayerProjection&)> change={}) {
    surface_batch_fixture=[change](const FileData& cdb,std::span<const StarfieldLitMaterialRequest> requests) {
        ++batches;cdb_seen=&cdb;requests_seen.assign(requests.begin(),requests.end());
        check(mesh_decodes==expected_mesh_decodes,"surface batch must follow every declared mesh");
        std::vector<StarfieldSurfaceProjection> out;
        for(const auto& request:requests) {
            check(request.context.vertex_count==3&&request.context.uv2_count==3,"wire-owned mesh/UV2 context must reach projector");
            auto p=projected_two(cdb);if(change)change(p);out.emplace_back(std::move(p));
        }
        return out;
    };
}
Provider two_fixture() {
    auto p=reset();retained.geometries.resize(1);expected_mesh_decodes=1;
    for(size_t i=0;i<two_files.size();++i)p.files[two_files[i]]=file(two_files[i],i==0?0:i==1||i==3?1:2);
    surface_stream_fixture=[](StarfieldShadingMesh& s) {
        s.mesh.color_count=s.mesh.uv2_count=3;
        s.surface_streams.rgba8={{{201,83,17,127}},{{11,129,53,255}},{{0,37,191,33}}};
        s.surface_streams.uv2={{.25f,.75f},{.5f,.25f},{.75f,.5f}};
    };
    install_two_projection();return p;
}
void reject_arm(LitSurfaceInputs input) {
    try {lit_assembly::validate_surface_input_arm(input);}
    catch(const Error& e) {check(e.code()=="invalid_lit_binding","wrong arm rejection");return;}
    throw std::runtime_error("ambiguous surface arm accepted");
}
void reject_stream_budget(Provider& provider,const FileData& cdb,uint32_t surfaces,uint64_t limit,unsigned ordinal) {
    bool returned=false;
    const auto context=error("resource_limit",[&]{(void)load(provider,cdb,{surfaces,100,limit});returned=true;},"mesh",int(ordinal));
    const Json expected=Json::Object{{"logical_nif","meshes/object.nif"},{"root_block",2u},
        {"stage","mesh"},{"retained_ordinal",ordinal},{"geometry_block",4+3*ordinal},{"mesh_slot",0},
        {"logical_mesh","geometries/part0.mesh"},
        {"cause",Json::Object{{"code","resource_limit"},
            {"message","Lit object saved surface streams exceed geometry budget"},{"context",Json::object()}}}};
    check(context==expected,"stream budget failure must retain exact member identity and original cause");
    check(!returned&&mesh_decodes==1&&batches==1,"stream admission fails after mesh and one complete projection, without publishing an asset");
    check(provider.reads.size()==2&&provider.reads.at("meshes/object.nif")==1&&
        provider.reads.at("geometries/part0.mesh")==1,"stream budget must precede all DDS IO, including cached shared-mesh members");
    no_dds_reads(provider);
}
void run_two_layer_assembly_controls() {
    const auto cdb=file("materials/two.cdb");auto p=two_fixture();const auto out=load(p,*cdb,{1,10,192});
    check(out.base.surfaces.size()==1&&out.inputs.size()==1,"one complete typed source surface");
    check(requests_seen[0].context.color_count==3,"source color count must cross the batch boundary");
    const auto& input=out.inputs[0];const auto& surface=out.base.surfaces[0];
    lit_assembly::validate_surface_input_arm(input);
    check(input.two_layer&&input.surface_streams&&surface.material.root_template=="reference-opaque-two-layer-v1"&&!surface.diffuse&&surface.material.diffuse_logical.empty(),"two-layer raster must never be a legacy white/diffuse proxy");
    check(input.material.base.source.sha256.empty()&&input.material.evidence==Json{}&&!input.textures[0],"unused legacy arm canonical");
    auto raster=surface.material.metadata;check(raster["projection"]==Json(Json::Object{{"raw_raster",7}}),"original raster evidence lost");
    check(input.surface_streams->rgba8[0]==std::array<uint8_t,4>{201,83,17,127}&&input.surface_streams->uv2[0].x==.25f,"owned typed streams retained, no UV1 replacement");
    check(lit_assembly::surface_stream_bytes(*input.surface_streams)==36,"RGBA4+UV2x8 saved bytes");
    check(out.evidence.dump().find("\"geometry_bytes\":192")!=std::string::npos,"actual saved streams included in object geometry budget");
    check(out.base.required_files.size()==10&&p.reads.size()==9&&roles.size()==5,"all seven DDS plus NIF/mesh/CDB are required");
    for(const auto& [name,n]:p.reads)check(n==1,"actual normalized file IO shared across purposes");
    check(!input.two_layer->layers[1].textures[0]&&input.two_layer->layers[1].projection.bindings[0].kind==LitBindingKind::authored_constant,"fileless color must not fabricate a DDS");
    auto json=lit_asset_to_json(out);const auto entries=json["inputs"].dump();
    check(entries.find("\"two_layer\":")!=std::string::npos&&entries.find("\"surface_streams\":")!=std::string::npos&&entries.find("\"material_source\":")==std::string::npos,"new JSON arm complete, without legacy empty fields");
    auto mismatched=out;mismatched.inputs[0].two_layer.reset();mismatched.inputs[0].surface_streams.reset();
    try {(void)lit_asset_to_json(mismatched);throw std::runtime_error("new raster serialized through legacy arm");}
    catch(const Error& e) {check(e.code()=="invalid_lit_binding","raster/arm mismatch must reject instead of creating a white legacy proxy");}
    auto wrong=input;wrong.material.base.source.sha256="unused-source";reject_arm(wrong);
    wrong=input;wrong.material.evidence=Json::object();reject_arm(wrong);
    wrong=input;wrong.material.bindings[4].constant[2]=1;reject_arm(wrong);
    wrong=input;wrong.textures[0]=input.two_layer->layers[0].textures[0];reject_arm(wrong);
    wrong=input;wrong.surface_streams.reset();reject_arm(wrong);
    LitSurfaceInputs legacy;legacy.surface_streams=input.surface_streams;reject_arm(legacy);
    for(const auto* missing:two_files) {
        auto q=two_fixture();q.files.erase(missing);
        install_two_projection([](auto& v){v.detail_enabled=false;v.blender.use_detail_mask=false;v.blender.use_vertex_mask=false;v.blender.channels={false,false,false,false,false};});
        bool returned=false;
        const auto context=error("missing_asset",[&]{(void)load(q,*cdb);returned=true;},"material-bindings",0).dump();
        check(!returned&&context.find(missing)!=std::string::npos,"off/Red0 cannot suppress declared dependency failure");
    }
    auto alias=two_fixture();install_two_projection([](auto& v){v.blender_mask.logical_path=two_files[2];v.detail_mask.logical_path=two_files[2];});
    const auto shared=load(alias,*cdb);const auto& masks=*shared.inputs[0].two_layer;
    check(alias.reads.at(two_files[2])==1&&alias.reads.size()==7,"PBR and masks must share actual file IO");
    check(masks.blender_mask.texture!=masks.detail_mask.texture&&masks.blender_mask.texture!=masks.layers[0].textures[2],"purpose qualification cannot alias AO/PBR or the other mask");
    // Base payload is 156 bytes; owned RGBA8+UV2 adds 36. Exact 192
    // succeeded above; 191 must reject with the original member/cause intact.
    auto budget=two_fixture();reject_stream_budget(budget,*cdb,1,191,0);
    // Two members share one decoded mesh, but each saves its own 36-byte
    // streams: 312+36 fits 383; the second stream charge reaches 384.
    auto later_budget=two_fixture();retained.geometries.push_back(retained.geometries[0]);
    retained.geometries.back().block=7;retained.geometries.back().shader=8;
    auto later_binding=selected[4];later_binding.geometry_block=7;later_binding.shader_block=8;selected[7]=later_binding;
    reject_stream_budget(later_budget,*cdb,2,383,1);
    auto partial=two_fixture();surface_stream_fixture=[](auto& s){s.mesh.color_count=1;s.mesh.uv2_count=3;s.surface_streams.rgba8.resize(1);s.surface_streams.uv2.resize(3);};
    error("invalid_lit_binding",[&]{load(partial,*cdb);});check(roles.empty(),"partial owned streams never silently fill");
    auto swapped=two_fixture();install_two_projection([](auto& v){v.detail_mask.purpose=ScalarMaskPurpose::blender;});
    error("invalid_lit_binding",[&]{load(swapped,*cdb);});check(roles.empty(),"mask swap rejected before DDS IO");
    auto nonfinite=two_fixture();install_two_projection([](auto& v){v.layers[1].uv.scale.x=std::numeric_limits<float>::infinity();});
    error("invalid_lit_binding",[&]{load(nonfinite,*cdb);});check(roles.empty(),"bad second-layer UV before any binding");
    auto second=two_fixture();retained.geometries.push_back(StarfieldDiagnosticGeometry{});retained.geometries.back()=retained.geometries[0];
    retained.geometries.back().block=7;retained.geometries.back().shader=8;
    auto b=selected[4];b.geometry_block=7;b.shader_block=8;selected[7]=b;
    surface_batch_fixture=[](const FileData&,std::span<const StarfieldLitMaterialRequest> r)->std::vector<StarfieldSurfaceProjection>{
        ++batches;check(r.size()==2,"whole retained request roster");
        throw Error("unsupported_starfield_lit_material","bad second material",Json::Object{{"request_ordinal",1}});
    };
    error("unsupported_starfield_lit_material",[&]{load(second,*cdb);},"material-projection");
    check(roles.empty()&&second.reads.size()==2,"bad second request cannot bind/publish first prefix; shared mesh read once");
}
}
#ifndef BGS_TWO_LAYER_ASSEMBLY_NO_MAIN
int main() {
    try {run_two_layer_assembly_controls();std::cout<<"PASS "<<checks<<" typed two-layer assembly controls\n";return 0;}
    catch(const std::exception& e){std::cerr<<"FAIL two-layer assembly: "<<e.what()<<'\n';return 1;}
}
#endif
