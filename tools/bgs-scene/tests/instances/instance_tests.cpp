#include "bgs_scene/instances.hpp"
#include "allocation_probe.hpp"
#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>

using namespace bgs::scene;
namespace {
size_t checks{};
size_t vertex_copy_request_bytes{};
Json allocation_evidence=Json::object();
void check(bool yes,const char* message) { ++checks; if (!yes) throw std::runtime_error(message); }
bool near(float a,float b) { return std::abs(double(a)-b)<0.0001; }
void point(Vec3 a,Vec3 b,const char* why) { check(near(a.x,b.x)&&near(a.y,b.y)&&near(a.z,b.z),why); }
void matrix(const Mat4& a,const Mat4& b,const char* why) {
    for (size_t i=0;i<16;++i) check(near(a.m[i],b.m[i]),why);
}
Json matrix_json(const Mat4& m) { auto a=Json::array(); for (auto x:m.m) a.push_back(x); return a; }
Json request_json(const allocation_probe::Capture& capture) {
    auto rows=Json::array();
    for (size_t i=0;i<capture.count;++i) rows.push_back(Json::Object{
        {"bytes",capture.requests[i].bytes},{"allocation_base",capture.requests[i].base}});
    return Json::Object{{"requests",std::move(rows)},{"overflow",capture.overflow}};
}
size_t request_count(const allocation_probe::Capture& capture,size_t bytes) {
    size_t count=0;
    for (size_t i=0;i<capture.count;++i) if(capture.requests[i].bytes==bytes) ++count;
    return count;
}
bool contains(const allocation_probe::Request& request,const Vertex* data,size_t bytes) {
    const auto address=reinterpret_cast<uintptr_t>(data);
    return address>=request.base && address-request.base<=request.bytes && bytes<=request.bytes-(address-request.base);
}
void calibrate_copy_probe() {
    std::vector<Vertex> original(1009,{{1,2,3},{0.25f,0.75f}});
    auto trials=Json::array();
    for (size_t repeat=0;repeat<3;++repeat) {
        allocation_probe::begin();
        const auto copied=allocation_probe::reference_copy(original);
        const auto capture=allocation_probe::end();
        auto row=request_json(capture);
        row["repeat"]=repeat; row["payload_bytes"]=original.size()*sizeof(Vertex);
        row["source_data"]=reinterpret_cast<uintptr_t>(original.data());
        row["copied_data"]=reinterpret_cast<uintptr_t>(copied.data());
        row["capacity"]=copied.capacity();
        row["original_exact_size_matches"]=request_count(capture,original.size()*sizeof(Vertex));
        allocation_evidence["latest_calibration"]=row;
        check(!capture.overflow&&capture.count==1,"reference vector copy must expose exactly one allocation request");
        const auto& request=capture.requests[0];
        check(copied.size()==1009&&copied.capacity()==1009&&copied.data()!=original.data(),"reference copy owns a distinct exact-size vector");
        check(contains(request,copied.data(),copied.size()*sizeof(Vertex)),"reference request must contain actual copied vertex storage");
        if (repeat==0) vertex_copy_request_bytes=request.bytes;
        check(request.bytes==vertex_copy_request_bytes,"reference copy request size must be stable across repetitions");
        row["data_offset_from_allocation"]=reinterpret_cast<uintptr_t>(copied.data())-request.base;
        for (size_t i=0;i<copied.size();++i) {
            check(copied[i].position.x==1&&copied[i].position.y==2&&copied[i].position.z==3&&
                copied[i].uv.x==0.25f&&copied[i].uv.y==0.75f,"reference copy values survive optimized compilation");
        }
        trials.push_back(std::move(row));
    }
    allocation_evidence["reference_copies"]=std::move(trials);
    allocation_evidence["vertex_copy_request_bytes"]=vertex_copy_request_bytes;
    allocation_evidence["compiler_msc_ver"]=_MSC_VER;
    allocation_evidence["stl_update"]=_MSVC_STL_UPDATE;
    allocation_evidence["observer_separate_translation_unit"]=true;
    allocation_evidence["observer_noinline_atomic_state"]=true;
}
template<class F> void rejects(F&& f,std::string_view code,const char* why) {
    try { f(); }
    catch (const Error& e) { check(e.code()==code,why); return; }
    throw std::runtime_error(why);
}
template<class F> void rejects_before_copy(F&& f,std::string_view code,const char* why) {
    check(vertex_copy_request_bytes!=0,"negative admission needs a calibrated positive copy probe");
    allocation_probe::begin();
    try { rejects(f,code,why); }
    catch (...) { allocation_probe::end(); throw; }
    const auto capture=allocation_probe::end();
    check(!capture.overflow,"negative admission allocation capture must not truncate");
    if (request_count(capture,vertex_copy_request_bytes)!=0) {
        allocation_evidence["premature_copy_capture"]=request_json(capture);
    }
    check(request_count(capture,vertex_copy_request_bytes)==0,"admission must precede the first vertex-array copy");
}
std::shared_ptr<const DdsTexture> texture(uint32_t pitch=4,uint32_t height=1,
    TextureFormat format=TextureFormat::Rgba8) {
    auto f=std::make_shared<FileData>(); f->source={"textures/unit.dds",{},0,"texture-hash"};
    const uint32_t rows=format==TextureFormat::Rgba8 ? height : (height+3)/4;
    f->bytes.resize(size_t(pitch)*rows); f->source.size=f->bytes.size();
    auto t=std::make_shared<DdsTexture>(); t->file=f; t->format=format;
    t->width=format==TextureFormat::Rgba8 ? 1u : 4u; t->height=height;
    t->mips.push_back({t->width,height,pitch,0,f->bytes.size()});
    return t;
}
LoadedAsset source(size_t count=2,size_t vertices=3) {
    LoadedAsset a; a.game="synthetic-preview";
    a.nif={"meshes/unit.nif",std::filesystem::path("synthetic-input/meshes/unit.nif"),13,"nif-hash"};
    a.required_files={a.nif,{"materials/unit.bgsm",std::filesystem::path("synthetic-input/materials/unit.bgsm"),17,"material-hash"}};
    a.metadata=Json::Object{{"scene_scope","selected-geometry-only"},{"whole_weapon_claim",false},
        {"instance_count",999},{"world_matrix","opaque-not-runtime"}};
    a.unsupported_features={"source-warning"}; a.unconsumed_features={"source-unconsumed"};
    const auto t=texture();
    for (size_t i=0;i<count;++i) {
        Surface s; s.block_index=7; s.name="same NIF block";
        s.world.m[3]=float(3+i); s.world.m[7]=4; s.world.m[11]=5;
        s.vertices.resize(vertices,{{0,0,0},{0.25f,0.75f}});
        s.vertices[0].position={1,0,0}; s.vertices[1].position={0,1,0};
        s.indices={0,1,2}; s.diffuse=t;
        s.material.source=a.required_files[1]; s.material.diffuse_logical="textures/unit.dds";
        s.material.uv_scale={2,3}; s.material.uv_offset={0.125f,-0.25f};
        s.material.wrap_u=false; s.material.two_sided=true;
        s.material.metadata=Json::Object{{"binding","opaque evidence"}};
        s.metadata=Json::Object{{"world_matrix",Json::Array{0,0,0}}, {"source_surface_index",999}};
        a.surfaces.push_back(std::move(s));
    }
    // Deliberately stale bounds: the result must derive bounds from all vertices.
    a.world_bounds={{-999,-999,-999},{999,999,999},true};
    return a;
}
std::vector<AssetPlacement> placements(size_t n) {
    std::vector<AssetPlacement> p;
    for (size_t i=0;i<n;++i) p.push_back({"instance-"+std::to_string(i),{}});
    return p;
}
void transforms() {
    auto m=make_preview_placement({10,20,30},{0,0,90},2);
    point(transform_point(m,{1,2,3}),{6,22,36},"T*Rz*S independent point");
    // Hand-rolled successive coordinates, not a second call to multiply():
    // (1,2,3)*2 -> Rx90 (2,-6,4) -> Ry90 (4,-6,-2)
    // -> Rz90 (6,4,-2) -> translation (16,24,28).
    point(transform_point(make_preview_placement({10,20,30},{90,90,90},2),{1,2,3}),
        {16,24,28},"all Euler axes in Rz*Ry*Rx order");
    matrix(make_preview_placement({},{},1),{},"identity placement");
    matrix(make_preview_placement({},{0,0,450},1),make_preview_placement({},{0,0,90},1),"degree wrapping");
    for (float bad:{0.0f,-1.0f,std::numeric_limits<float>::infinity(),std::numeric_limits<float>::quiet_NaN()})
        rejects([&]{make_preview_placement({},{},bad);},"invalid_arguments","scale must be positive finite");
    for (float bad:{std::numeric_limits<float>::infinity(),std::numeric_limits<float>::quiet_NaN()}) {
        for (size_t axis=0;axis<3;++axis) {
            Vec3 t{},r{}; if(axis==0)t.x=bad; if(axis==1)t.y=bad; if(axis==2)t.z=bad;
            rejects([&]{make_preview_placement(t,{},1);},"invalid_arguments","translation finite");
            if(axis==0)r.x=bad; if(axis==1)r.y=bad; if(axis==2)r.z=bad;
            rejects([&]{make_preview_placement({},r,1);},"invalid_arguments","Euler finite");
        }
    }
    const auto large=make_preview_placement({},{std::numeric_limits<float>::max(),0,0},1);
    for (auto x:large.m) check(std::isfinite(x),"large finite angles reduced before radians");
}
void identities() {
    auto p=placements(1);
    validate_asset_placements(p);
    p[0].id=std::string(256,'a'); validate_asset_placements(p);
    p[0].id=std::string(257,'a');
    rejects([&]{validate_asset_placements(p);},"invalid_arguments","ID byte limit");
    p[0].id.clear(); for (size_t i=0;i<128;++i) p[0].id+="é";
    validate_asset_placements(p);
    p[0].id+="a";
    rejects([&]{validate_asset_placements(p);},"invalid_arguments","UTF8 ID limit counts bytes, not characters");
    p[0].id=std::string(128,'\xc3');
    rejects([&]{validate_asset_placements(p);},"invalid_arguments","invalid UTF8 continuation");
    p[0].id="实例-\xf0\x9f\x9a\x80"; validate_asset_placements(p);
    p={{"A",{}},{"a",{}}}; validate_asset_placements(p);
    p[1].id="A";
    rejects([&]{validate_asset_placements(p);},"invalid_arguments","case-sensitive duplicate ID");
    for (const auto& bad:std::vector<std::string>{"",std::string("x\0y",3),"a\n", "\x7f", "\xc2\x80",
            "\xc2\x9f", "\xc0\x80", "\xed\xa0\x80", "\xf4\x90\x80\x80", "\x80", "\xe2\x82"}) {
        p={{bad,{}}}; rejects([&]{validate_asset_placements(p);},"invalid_arguments","invalid/control ID accepted");
    }
    for (unsigned c=0;c<32;++c) {
        p={{std::string(1,char(c)),{}}};
        rejects([&]{validate_asset_placements(p);},"invalid_arguments","C0 control accepted");
    }
    for (unsigned c=128;c<=159;++c) {
        p={{std::string("\xc2")+char(c),{}}};
        rejects([&]{validate_asset_placements(p);},"invalid_arguments","C1 control accepted");
    }
    p={{"\xc2\xa0",{}},{"é",{}},{"e\xcc\x81",{}}}; validate_asset_placements(p);
    p=placements(64); validate_asset_placements(p);
    p=placements(65); rejects([&]{validate_asset_placements(p);},"resource_limit","65 instances accepted");
    p.clear(); rejects([&]{validate_asset_placements(p);},"invalid_arguments","empty explicit list accepted");
    p=placements(1);
    for (size_t i=0;i<16;++i) {
        auto bad=p; bad[0].transform.m[i]=std::numeric_limits<float>::infinity();
        rejects([&]{validate_asset_placements(bad);},"invalid_arguments","placement element finite guard");
    }
    for (size_t i=12;i<16;++i) {
        auto bad=p; bad[0].transform.m[i]=i==15 ? 2.0f : 0.001f;
        rejects([&]{validate_asset_placements(bad);},"invalid_arguments","placement affine guard");
    }
    p[0].transform.m[0]=0;
    rejects([&]{validate_asset_placements(p);},"invalid_arguments","singular placement accepted");
    p[0].transform.m[0]=-1;
    rejects([&]{validate_asset_placements(p);},"invalid_arguments","mirror placement accepted");
}
Json composition() {
    auto a=source(); const auto before=a.metadata; const auto original=a.surfaces[0].vertices;
    std::vector<AssetPlacement> p{{"identity",{}},{"turned",make_preview_placement({10,20,30},{0,0,90},2)}};
    auto result=instantiate_asset(a,p);
    check(result.source_surface_count==2&&result.placements.size()==2&&result.asset.surfaces.size()==4,"flatten count");
    check(result.asset.required_files.size()==a.required_files.size(),"dependencies must not repeat per instance");
    for (size_t i=0;i<a.required_files.size();++i) {
        const auto& f=result.asset.required_files[i]; const auto& old=a.required_files[i];
        check(f.logical_path==old.logical_path&&f.physical_path==old.physical_path&&f.size==old.size&&f.sha256==old.sha256,
            "dependency provenance stays unique and unchanged");
    }
    check(result.asset.nif.logical_path==a.nif.logical_path&&result.asset.nif.physical_path==a.nif.physical_path&&
        result.asset.nif.size==a.nif.size&&result.asset.nif.sha256==a.nif.sha256,"source NIF identity");
    check(result.asset.game==a.game&&result.asset.unsupported_features==a.unsupported_features&&
        result.asset.unconsumed_features==a.unconsumed_features,"source declarations preserved");
    for (size_t k=0;k<4;++k) {
        const auto& s=result.asset.surfaces[k]; const auto& old=a.surfaces[k%2];
        const auto& origin=result.surface_sources[k];
        check(origin.instance_index==k/2&&origin.source_surface_index==k%2,"typed source indices independent of block index");
        check(s.block_index==7&&s.name==old.name,"repeated NIF block and name preserved");
        matrix(origin.source_world,old.world,"typed source world retained");
        check(s.vertices.data()!=old.vertices.data()&&s.indices.data()!=old.indices.data(),"CPU arrays copied, not aliased");
        check(s.indices==old.indices&&s.vertices.size()==old.vertices.size(),"source arrays sizes/index values");
        for (size_t j=0;j<s.vertices.size();++j) {
            point(s.vertices[j].position,old.vertices[j].position,"local position unchanged");
            check(s.vertices[j].uv.x==old.vertices[j].uv.x&&s.vertices[j].uv.y==old.vertices[j].uv.y,"local UV unchanged");
        }
        check(s.diffuse==old.diffuse&&s.diffuse->file==old.diffuse->file,"texture and file shared ownership");
        check(s.material.source.sha256==old.material.source.sha256&&s.material.source.logical_path==old.material.source.logical_path&&
            s.material.source.physical_path==old.material.source.physical_path&&s.material.source.size==old.material.source.size&&
            s.material.uv_scale.x==2&&s.material.uv_scale.y==3&&s.material.uv_offset.x==0.125f&&s.material.uv_offset.y==-0.25f&&
            !s.material.wrap_u&&s.material.two_sided&&s.material.metadata==old.material.metadata,"material source and values retained");
        check(s.metadata==old.metadata,"opaque surface JSON must not drive runtime or be rewritten");
    }
    // Noncommuting source translation distinguishes placement*source from source*placement.
    point(transform_point(result.asset.surfaces[2].world,{1,0,0}),{2,28,40},"placement before source in column-vector composition");
    point(result.asset.world_bounds.min,{0,4,5},"bounds recomputed from vertices minimum");
    point(result.asset.world_bounds.max,{5,30,40},"bounds recomputed from vertices maximum");
    check(result.asset.world_bounds.valid,"result bounds valid");
    check(a.metadata==before&&a.world_bounds.min.x==-999&&a.surfaces.size()==2&&
        a.surfaces[0].vertices[0].position.x==original[0].position.x&&a.surfaces[0].world.m[3]==3,"source asset unchanged");
    check(result.asset.metadata["source_metadata"]==a.metadata&&result.asset.metadata["scope"]==Json("controlled-asset-instances"),"new scope separate from opaque source evidence");
    const auto output=instance_preview_to_json(result);
    auto expected_placements=Json::array(),expected_sources=Json::array();
    for (size_t i=0;i<p.size();++i) expected_placements.push_back(Json::Object{
        {"instance_index",i},{"id",p[i].id},{"placement_matrix",matrix_json(p[i].transform)}});
    for (size_t k=0;k<4;++k) expected_sources.push_back(Json::Object{{"surface_index",k},
        {"instance_index",k/2},{"instance_id",p[k/2].id},{"source_surface_index",k%2},
        {"source_world",matrix_json(a.surfaces[k%2].world)},{"world_matrix",matrix_json(result.asset.surfaces[k].world)}});
    auto copy=output;
    check(copy["placements"]==expected_placements&&copy["surface_sources"]==expected_sources,"evidence serializes typed placement/origin/world state");
    check(copy["coordinate_authority"]==Json("caller-defined-preview-space")&&copy["same_asset_repeated"]==Json(true),"coordinate and repetition authority");
    std::reverse(p.begin(),p.end()); const auto reversed=instantiate_asset(a,p);
    matrix(reversed.asset.surfaces[0].world,result.asset.surfaces[2].world,"reorder retains world by instance ID");
    p.resize(1); const auto removed=instantiate_asset(a,p);
    check(removed.asset.surfaces.size()==2&&removed.placements[0].id=="turned","removal leaves no prior instance");
    auto one=instantiate_asset(a,placements(1));
    check(one.asset.surfaces.size()==2&&one.placements[0].id=="instance-0","explicit identity retains instance mode");
    one.surface_sources.pop_back();
    rejects([&]{instance_preview_to_json(one);},"malformed_input","mapping count mismatch accepted");
    one=instantiate_asset(a,placements(1)); one.surface_sources[0].instance_index=1;
    rejects([&]{instance_preview_to_json(one);},"malformed_input","bad instance mapping accepted");
    one=instantiate_asset(a,placements(1)); one.surface_sources[0].source_surface_index=2;
    rejects([&]{instance_preview_to_json(one);},"malformed_input","bad source mapping accepted");
    return output;
}
void bad_source_matrices() {
    auto p=placements(1); auto a=source(1,1009);
    // Required directed negatives: identity does not repair singular/mirror source.
    a.surfaces[0].world.m[0]=0;
    rejects_before_copy([&]{instantiate_asset(a,p);},"malformed_input","identity plus singular source accepted");
    a.surfaces[0].world.m[0]=-1;
    rejects_before_copy([&]{instantiate_asset(a,p);},"malformed_input","identity plus mirror source accepted");
    a.surfaces[0].world={};
    for (size_t i=0;i<16;++i) {
        auto old=a.surfaces[0].world; a.surfaces[0].world.m[i]=std::numeric_limits<float>::quiet_NaN();
        rejects_before_copy([&]{instantiate_asset(a,p);},"malformed_input","source finite guard");
        a.surfaces[0].world=old;
    }
    a.surfaces[0].world.m[12]=0.001f;
    rejects_before_copy([&]{instantiate_asset(a,p);},"malformed_input","source affine guard");
    a.surfaces[0].world={}; a.surfaces[0].world.m[0]=std::numeric_limits<float>::max();
    p[0].transform.m[0]=2;
    rejects_before_copy([&]{instantiate_asset(a,p);},"malformed_input","composed matrix overflow guard");
    a.surfaces[0].world={}; a.surfaces[0].world.m[0]=std::numeric_limits<float>::denorm_min();
    p[0].transform.m[0]=0.25f;
    rejects_before_copy([&]{instantiate_asset(a,p);},"malformed_input","composed determinant underflow guard");
    p=placements(1); a.surfaces[0].world={}; a.surfaces[0].world.m[0]=std::numeric_limits<float>::max();
    a.surfaces[0].vertices[0].position.x=2;
    rejects_before_copy([&]{instantiate_asset(a,p);},"malformed_input","transformed vertex overflow before copy");
    a=source(1,1009); p=placements(2); a.surfaces.push_back(a.surfaces[0]); a.surfaces[1].world.m[0]=-1;
    rejects_before_copy([&]{instantiate_asset(a,p);},"malformed_input","later source matrix validated before any copy");
    a=source(1,1009); p=placements(2); p[1].transform.m[0]=-1;
    rejects_before_copy([&]{instantiate_asset(a,p);},"invalid_arguments","later placement validated before any copy");
    a=source(1,1009); p=placements(1); a.surfaces[0].vertices[0].uv.x=std::numeric_limits<float>::quiet_NaN();
    rejects_before_copy([&]{instantiate_asset(a,p);},"malformed_input","source UV finite guard before copy");
    a.surfaces.clear();
    rejects([&]{instantiate_asset(a,p);},"malformed_input","empty source accepted");
}
void budgets() {
    auto p=placements(64); auto a=source(64);
    check(instantiate_asset(a,p).asset.surfaces.size()==4096,"4096 surfaces boundary allowed");
    a.surfaces.push_back(a.surfaces[0]);
    rejects([&]{instantiate_asset(a,p);},"resource_limit","4097+ flattened surfaces accepted");
    a=source(1);
    // 64 draws of the same 8-MiB payload exceed the limit once per-draw
    // geometry is included. Only one payload is allocated (and stays shared).
    const auto t=texture(4096,2048); a.surfaces[0].diffuse=t;
    check(instantiate_asset(a,placements(63)).asset.surfaces.size()==63,"below upload limit accepted");
    rejects([&]{instantiate_asset(a,p);},"resource_limit","shared texture must be charged per draw plus geometry");
    a=source(1,1009); a.surfaces[0].diffuse=t;
    rejects_before_copy([&]{instantiate_asset(a,p);},"resource_limit","upload budget before copy");
    a=source(1);
    constexpr uint32_t pitch=uint32_t(preview_upload_budget/64-3*sizeof(Vertex)-3*sizeof(uint32_t));
    a.surfaces[0].diffuse=texture(pitch);
    check(instantiate_asset(a,p).asset.surfaces.size()==64,"exact 512 MiB budget allowed");
    a.surfaces[0].diffuse=texture(pitch+1);
    rejects([&]{instantiate_asset(a,p);},"resource_limit","padded row pitch, not texel width, charged");
    // BC rows are ceil(height/4), not pixel rows; shared ownership is unchanged.
    a.surfaces[0].diffuse=texture(pitch/2,8,TextureFormat::Bc1);
    check(instantiate_asset(a,p).asset.surfaces.size()==64,"BC block rows at exact budget");
    auto mip=std::make_shared<DdsTexture>(*a.surfaces[0].diffuse);
    mip->mips.push_back({2,4,8,0,8}); a.surfaces[0].diffuse=mip;
    rejects([&]{instantiate_asset(a,p);},"resource_limit","all mip uploads charged");
    // Overflow-shaped mip arithmetic is rejected without allocating its payload.
    auto bad=std::make_shared<DdsTexture>(*t); bad->height=UINT32_MAX;
    bad->mips[0].height=UINT32_MAX; bad->mips[0].row_pitch=UINT32_MAX;
    a.surfaces[0].diffuse=bad;
    rejects([&]{instantiate_asset(a,p);},"resource_limit","oversized mip arithmetic admitted");
    a=source(1); a.surfaces[0].diffuse=texture(16,4,TextureFormat::Bc3);
    check(instantiate_asset(a,placements(1)).asset.surfaces[0].diffuse==a.surfaces[0].diffuse,"BC3 ownership and block-row admission");
    a.surfaces[0].diffuse.reset();
    rejects([&]{instantiate_asset(a,placements(1));},"missing_asset","missing diffuse accepted");
    a=source(1,1009); const auto one=placements(1);
    auto actual_trials=Json::array();
    for (size_t repeat=0;repeat<3;++repeat) {
        allocation_probe::begin();
        const auto accepted=instantiate_asset(a,one);
        const auto capture=allocation_probe::end();
        allocation_evidence["actual_instance_copy"]=request_json(capture);
        check(!capture.overflow&&request_count(capture,vertex_copy_request_bytes)==1&&accepted.asset.surfaces.size()==1,
            "copy probe observes positive copy");
        const auto& copied=accepted.asset.surfaces[0].vertices;
        size_t containing=0;
        for (size_t i=0;i<capture.count;++i) if (capture.requests[i].bytes==vertex_copy_request_bytes&&
            contains(capture.requests[i],copied.data(),copied.size()*sizeof(Vertex))) ++containing;
        check(containing==1&&copied.size()==1009&&copied.data()!=a.surfaces[0].vertices.data(),
            "observed instance request belongs to the distinct copied vertex array");
        auto& row=allocation_evidence["actual_instance_copy"];
        row["copied_data"]=reinterpret_cast<uintptr_t>(copied.data());
        row["matching_vertex_requests"]=containing; row["repeat"]=repeat;
        actual_trials.push_back(row);
    }
    allocation_evidence["actual_instance_copies"]=std::move(actual_trials);
}
}
int main(int argc,char** argv) {
    try {
        const std::string group=argc>1 ? argv[1] : "all";
        Json evidence;
        check(group=="all"||group=="probe"||group=="transforms"||group=="identities"||
            group=="composition"||group=="matrices"||group=="budgets","unknown test group");
        calibrate_copy_probe();
        if(group=="all"||group=="transforms") transforms();
        if(group=="all"||group=="identities") identities();
        if(group=="all"||group=="composition") evidence=composition();
        if(group=="all"||group=="matrices") bad_source_matrices();
        if(group=="all"||group=="budgets") budgets();
        check(checks>0,"unknown test group");
        std::cout << Json(Json::Object{{"status","passed"},{"checks",checks},{"group",group},
            {"instance_preview",evidence},{"allocation_probe",allocation_evidence}}).dump() << '\n';
        return 0;
    } catch (const std::exception& e) {
        allocation_probe::end();
        std::cerr << "instance_tests: " << e.what() << '\n';
        std::cerr << Json(Json::Object{{"allocation_probe",allocation_evidence}}).dump() << '\n'; return 1;
    }
}
