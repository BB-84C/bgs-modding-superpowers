// Assemble real production TUs against typed module doubles, not wire parsers.
// Link core + starfield_lit.cpp + lit_assembly_internal.cpp +
// starfield_lit_object.cpp + lit_object_limits.cpp + lit_assembly_support.cpp.
// Rename asset_to_json to lit_assembly_base_json_double as in lit_assembly_tests.
// No filesystem IO, renderer, CDB implementation or diagnostic_scene.cpp here.
#include "bgs_scene/lit_asset.hpp"
#include "bgs_scene/starfield_diagnostic_geometry.hpp"
#include <functional>
#include <iostream>
#include <limits>
#include <map>

using namespace bgs::scene;
namespace {
unsigned checks{}, batches{}, mesh_decodes{}, diagnostic_reads{};
unsigned expected_mesh_decodes{5};
const FileData* nif_seen{};
const FileData* cdb_seen{};
// Opt-in only for the multi-object scene driver. Lifetime counters above stay
// intact; every diagnostic NIF read starts a fresh object-local proof.
bool per_object_projection_proof=false;
struct ObjectProjectionProof {
    const FileData* nif{};
    const FileData* projected_nif{};
    unsigned object_ordinal{},projected_ordinal{},mesh_begin{},batch_begin{},mesh_after{},projection_calls{};
    bool succeeded{};
} object_proof;
struct ObjectDdsObservation {
    const FileData* nif{};
    unsigned object_ordinal{},mesh_decodes{},batches{};
};
std::vector<ObjectDdsObservation> object_dds_observations;
StarfieldDiagnosticBinding retained;
std::map<uint32_t,StarfieldGeometryBinding> selected;
std::map<std::string,StarfieldShadingMesh> meshes;
std::vector<StarfieldLitMaterial> materials;
std::vector<StarfieldLitMaterialRequest> requests_seen;
std::vector<LitRole> roles;
std::string rejected_selection;
bool reject_batch{}, short_batch{};
std::function<std::vector<StarfieldSurfaceProjection>(const FileData&,std::span<const StarfieldLitMaterialRequest>)> surface_batch_fixture;
std::function<void(StarfieldShadingMesh&)> surface_stream_fixture;
void check(bool ok,const char* message) { ++checks; if(!ok)throw std::runtime_error(message); }
std::shared_ptr<FileData> file(std::string name,uint8_t tag=0) {
    auto f=std::make_shared<FileData>();f->bytes={tag};
    // Evidence-only relative path; no test ever opens it.
    f->source={name,path_from_utf8("memory/"+name),1,sha256(f->bytes)};return f;
}
struct Provider final:ResourceProvider {
    std::map<std::string,std::shared_ptr<const FileData>> files;
    std::map<std::string,unsigned> reads;
    std::shared_ptr<const FileData> read(std::string_view name) override {
        const auto key=normalize_logical_path(name);++reads[key];
        const auto f=files.find(key);
        if(f==files.end())throw Error("missing_asset","missing typed fixture",Json::Object{{"path",key}});
        return f->second;
    }
    std::string scope() const override {return "memory retained-object controls";}
};
Provider reset() {
    batches=mesh_decodes=diagnostic_reads=0;expected_mesh_decodes=5;nif_seen=cdb_seen=nullptr;
    retained={};retained.root_block=2;selected.clear();meshes.clear();materials.clear();
    requests_seen.clear();roles.clear();rejected_selection.clear();reject_batch=short_batch=false;
    surface_batch_fixture={};surface_stream_fixture={};
    per_object_projection_proof=false;object_proof={};object_dds_observations.clear();
    Provider p;p.files["meshes/object.nif"]=file("meshes/object.nif");
    for(uint32_t i=0;i<5;++i) {
        const auto block=4+3*i;const auto mesh="geometries/part"+std::to_string(i)+".mesh";
        StarfieldDiagnosticGeometry g;g.block=block;g.mesh_slot=0;g.name="part"+std::to_string(i);
        g.shader=block+1;g.flags=14;g.serialized_transform.m[3]=float(i*10);
        g.mesh_slots[0]={true,3,3,64,mesh};retained.geometries.push_back(g);
        StarfieldGeometryBinding b;b.geometry_block=block;b.mesh_slot=0;b.shader_block=g.shader;
        b.name=g.name;b.logical_material="materials/part"+std::to_string(i)+".mat";
        b.nif_root_transform=g.serialized_transform;b.mesh_slots=g.mesh_slots;b.static_lighting_property=true;
        selected[block]=b;
        StarfieldShadingMesh s;s.mesh.vertices={{{0,0,0},{0,0}},{{1,0,0},{1,0}},{{0,1,0},{0,1}}};
        s.mesh.indices={0,1,2};s.mesh.uv1_count=3;
        s.frames={{{0,0,1},{1,0,0},1},{{0,0,1},{1,0,0},-1},{{0,0,1},{1,0,0},1}};
        meshes[mesh]=s;p.files[mesh]=file(mesh);
        StarfieldLitMaterial m;
        for(auto& channel:m.bindings)channel={LitBindingKind::reference_default,"",{1,1,1,1},Json{}};
        // One constant color, four real colors, three distinct color files.
        if(i==0)m.bindings[0]={LitBindingKind::authored_constant,"",{.02f,.02f,.02f,1},Json::Object{{"authored",true}}};
        else {
            auto path="textures/color"+std::to_string(i==2?1:i)+".dds";
            m.base.diffuse_logical=path;m.bindings[0]={LitBindingKind::texture,path,{},Json{}};
            p.files[path]=file(path,0);
        }
        // Four normals and five roughness files: 3+4+5=12 distinct DDS.
        auto normal="textures/normal"+std::to_string(i==4?2:i)+".dds";
        auto rough="textures/rough"+std::to_string(i)+".dds";
        m.bindings[1]={LitBindingKind::texture,normal,{},Json{}};p.files[normal]=file(normal,1);
        m.bindings[2]={LitBindingKind::texture,rough,{},Json{}};p.files[rough]=file(rough,2);
        m.evidence=Json::Object{{"projection_ordinal",i}};
        if(i==1) {m.color_transform.operation=LitColorOperation::multiply;m.color_transform.linear_tint={.7f,.8f,.9f,0};}
        if(i==4) {m.color_transform.operation=LitColorOperation::lerp;m.color_transform.linear_tint={.1f,.2f,.3f,1};}
        materials.push_back(m);
    }
    return p;
}
Json error(std::string_view code,const std::function<void()>& action,std::string_view stage={},int ordinal=-1) {
    try {action();}catch(const Error& e) {
        check(e.code()==code,"wrong object rejection");const auto text=e.context().dump();
        check(text.find("cause")!=std::string::npos,"object error must preserve cause");
        if(!stage.empty())check(text.find(std::string(stage))!=std::string::npos,"missing stage context");
        if(ordinal>=0) {
            check(text.find("\"retained_ordinal\":"+std::to_string(ordinal))!=std::string::npos,"missing retained ordinal");
            check(text.find("\"geometry_block\":"+std::to_string(4+3*ordinal))!=std::string::npos,"missing member block");
        }
        return e.context();
    }
    throw std::runtime_error("object unexpectedly succeeded");
}
void no_dds_reads(const Provider& p) {
    for(const auto& [name,count]:p.reads)
        check(!name.ends_with(".dds")||count==0,"rejected projection must not read any DDS");
    check(roles.empty(),"rejected projection must not decode any DDS role");
}
Json controller_audit_double(unsigned source) {
    // Opaque projector output, NOT a wire/schema/default-value oracle. The real
    // codec/profile and copy chronology are tested by the material module.
    return Json::Object{{"test_fixture","qualified-controller-projector-output"},
        {"source_event_sentinel",source},{"fresh_reset_sentinel",source+100},
        {"application_evaluated",false}};
}
bool has_controller_audit(Json evidence,const Json& source) {
    // Lookup a COPY: Json is output-only and a missing key inserts null. Never
    // mutate the loaded evidence while testing the exact projector subtree.
    return evidence["controller_audit"]==source;
}
Json expected_source_json(const SourceFile& source) {
    return Json::Object{{"logical_path",source.logical_path},{"physical_path",path_to_utf8(source.physical_path)},
        {"size",source.size},{"sha256",source.sha256}};
}
Json expected_channels(const std::array<float,4>& values) {
    return Json::Array{values[0],values[1],values[2],values[3]};
}
Json expected_public_inputs(const Provider& provider,const FileData& cdb) {
    // Independent expected /inputs array from the UNMODIFIED projector/mesh/DDS
    // fixtures, not from lit_asset_to_json or the assembled material. This pins
    // /inputs/<ordinal>/material_evidence/controller_audit structurally without
    // adding a JSON parser or searching for a matching subtree anywhere.
    constexpr std::array<const char*,5> names{"color","normal","roughness","metalness","occlusion"};
    auto inputs=Json::array();
    for(size_t ordinal=0;ordinal<materials.size();++ordinal) {
        const auto& material=materials[ordinal];auto bindings=Json::array(),frames=Json::array();
        for(size_t role=0;role<material.bindings.size();++role) {
            const auto& channel=material.bindings[role];auto evidence=channel.evidence;Json texture;
            const bool from_file=channel.kind==LitBindingKind::texture;
            evidence["binding_verified"]=true;evidence["file_loaded"]=from_file;
            if(from_file) {
                const auto& source=provider.files.at(normalize_logical_path(channel.logical_path))->source;
                evidence["bound_source"]=expected_source_json(source);
                evidence["binding_authority"]="actual role-qualified DDS load; no failure fallback to replacement or default";
                // Exact metadata supplied by this file's read_lit_dds double.
                texture=Json::Object{{"source",expected_source_json(source)},{"format",role==0?"BC1":role==1?"BC5_SNORM":"BC4_UNORM"},
                    {"role",names[role]},{"width",4u},{"height",4u},
                    {"mips",Json::Array{Json::Object{{"width",4u},{"height",4u},{"row_pitch",8u},{"source_offset",0u},{"size_bytes",1u}}}},
                    {"header_bytes",128u},{"dxgi_format",0u},{"srgb_tagged",false},{"file_eof",1u},
                    {"sampling_domain",role==0?"sRGB RGB decoded to linear":"linear; normal BC5 is already signed"}};
            }
            const char* kind=from_file?"texture":channel.kind==LitBindingKind::authored_constant?"authored_constant":"reference_default";
            bindings.push_back(Json::Object{{"role",names[role]},{"kind",kind},{"logical_path",channel.logical_path},
                {"constant",expected_channels(channel.constant)},{"constant_domain","shader-domain; linear RGB / signed tangent normal / linear R"},
                {"constant_used",!from_file},{"evidence",std::move(evidence)},{"texture",std::move(texture)}});
        }
        const auto& shading=meshes.at("geometries/part"+std::to_string(ordinal)+".mesh");
        for(const auto& frame:shading.frames)
            frames.push_back(Json::Object{{"normal",Json::Array{frame.normal.x,frame.normal.y,frame.normal.z}},
                {"tangent",Json::Array{frame.tangent.x,frame.tangent.y,frame.tangent.z}},{"handedness",frame.handedness}});
        auto enriched=material.evidence;
        enriched["diffuse_binding_verified"]=true;enriched["all_required_channel_bindings_verified"]=true;
        Json entry=Json::Object{{"surface_index",ordinal},{"bindings",std::move(bindings)},
            {"normal_strength",material.normal_strength},{"frames",std::move(frames)},
            {"frame_count",shading.frames.size()},{"frame_stride",sizeof(ShadingFrame)},
            {"material_evidence",std::move(enriched)},{"material_source",expected_source_json(cdb.source)}};
        const auto& transform=material.color_transform;
        if(transform.operation!=LitColorOperation::identity||transform.evidence!=Json{})
            entry["color_transform"]=Json::Object{{"operation",uint32_t(transform.operation)},
                {"linear_tint",expected_channels(transform.linear_tint)},{"evidence",transform.evidence}};
        inputs.push_back(std::move(entry));
    }
    return inputs;
}
bool public_inputs_match(const LitAsset& asset,const Json& expected) {
    auto document=lit_asset_to_json(asset);
    return document["inputs"]==expected;
}
LitAsset load(Provider& p,const FileData& cdb,LitObjectLimits limits={}) {
    return load_starfield_lit_object(p,"meshes/object.nif",cdb,2,limits);
}
}
namespace bgs::scene {
StarfieldDiagnosticBinding read_starfield_diagnostic_binding(const FileData& nif,uint32_t root,bool) {
    ++diagnostic_reads;check(root==2,"explicit footer root lost");nif_seen=&nif;
    if(per_object_projection_proof) {
        object_proof={};object_proof.nif=&nif;object_proof.object_ordinal=diagnostic_reads;
        object_proof.mesh_begin=mesh_decodes;object_proof.batch_begin=batches;
    }
    auto out=retained;out.source=nif.source;return out;
}
Json starfield_diagnostic_binding_to_json(const StarfieldDiagnosticBinding& b) {
    return Json::Object{{"root_block",b.root_block},{"retained_count",b.geometries.size()}};
}
StarfieldGeometryBinding read_starfield_geometry_binding(const FileData& nif,uint32_t block,uint32_t slot,bool,const FileData*,const std::map<std::string,Mat4>*) {
    check(&nif==nif_seen&&slot==0,"qualification must use original NIF and slot zero");
    if(!rejected_selection.empty()&&block==7)throw Error(rejected_selection,"selected qualification failed");
    auto out=selected.at(block);out.source=nif.source;return out;
}
Json starfield_geometry_binding_to_json(const StarfieldGeometryBinding& b) {
    return Json::Object{{"geometry_block",b.geometry_block},{"mesh_slot",b.mesh_slot}};
}
StarfieldShadingMesh read_starfield_shading_mesh(const FileData& f) {
    ++mesh_decodes;auto out=meshes.at(f.source.logical_path);out.mesh.source=f.source;return out;
}
StarfieldShadingMesh read_starfield_surface_mesh(const FileData& f) {
    auto out=read_starfield_shading_mesh(f);
    if(surface_stream_fixture)surface_stream_fixture(out);
    return out;
}
// Typed-module wiring double only. Preallocation ordering is tested separately
// with the REAL wire parser in export_admission_tests, not by this copied DTO.
StarfieldShadingMesh read_starfield_surface_mesh_admitted(const FileData& f,const StarfieldSurfaceMeshAdmission& admission) {
    auto out=read_starfield_surface_mesh(f);
    if(admission)admission({static_cast<uint32_t>(out.mesh.vertices.size()),static_cast<uint32_t>(out.mesh.indices.size()),
        out.mesh.uv1_count,out.mesh.uv2_count,out.mesh.color_count,
        static_cast<uint32_t>(out.frames.size()),static_cast<uint32_t>(out.frames.size())});
    return out;
}
StarfieldShadingMesh read_starfield_bind_pose_mesh(const FileData&,const StarfieldSurfaceMeshAdmission&,std::span<const Mat4>) {
    throw std::runtime_error("no bind-pose wire fixture in the object wiring double");
}
StarfieldLitMaterial project_starfield_lit_material(const FileData&,std::string_view,const StarfieldBaseMapContext&) {
    throw std::runtime_error("object must never call legacy single-material projector");
}
std::vector<StarfieldLitMaterial> project_starfield_object_lit_materials(const FileData& cdb,
    std::span<const StarfieldLitMaterialRequest> requests) {
    ++batches;cdb_seen=&cdb;requests_seen.assign(requests.begin(),requests.end());
    check(mesh_decodes==expected_mesh_decodes,"batch must follow all mesh/frame decodes");
    if(reject_batch)throw Error("unsupported_empty_controller","nonempty Controller mappings rejected",
        Json::Object{{"request_ordinal",1},{"logical_material",requests[1].logical_material},
            {"cause_code","unsupported_empty_controller"},{"mapping_count",1}});
    auto out=materials;for(auto& m:out)m.base.source=cdb.source;
    if(short_batch)out.pop_back();return out;
}
std::vector<StarfieldSurfaceProjection> project_starfield_object_surface_materials(const FileData& cdb,
    std::span<const StarfieldLitMaterialRequest> requests) {
    const auto project=[&]() {
        if(surface_batch_fixture)return surface_batch_fixture(cdb,requests);
        auto flat=project_starfield_object_lit_materials(cdb,requests);
        std::vector<StarfieldSurfaceProjection> result;
        for(auto& material:flat)result.emplace_back(std::move(material));
        return result;
    };
    if(!per_object_projection_proof)return project();
    object_proof.succeeded=false;++object_proof.projection_calls;
    check(object_proof.nif&&object_proof.nif==nif_seen&&object_proof.object_ordinal==diagnostic_reads,
        "projection requires the current diagnostic NIF");
    check(object_proof.projection_calls==1,"only one projection invocation per object");
    check(mesh_decodes-object_proof.mesh_begin==expected_mesh_decodes,
        "object projection must follow every current-object mesh decode");
    const auto* nif=object_proof.nif;const auto ordinal=object_proof.object_ordinal;
    const auto decoded=mesh_decodes;
    auto result=project(); // A throwing callback must never publish success.
    check(nif_seen==nif&&object_proof.nif==nif&&diagnostic_reads==ordinal&&
        object_proof.object_ordinal==ordinal&&mesh_decodes==decoded,
        "projection changed current-object NIF or mesh proof");
    check(batches-object_proof.batch_begin==1,"one completed batch per current object");
    object_proof.projected_nif=nif;object_proof.projected_ordinal=ordinal;
    object_proof.mesh_after=decoded;object_proof.succeeded=true;
    return result;
}
std::vector<StarfieldSurfaceProjection> detail::project_starfield_object_surface_materials_cached(
    const FileData& cdb,std::span<const StarfieldLitMaterialRequest> requests,std::shared_ptr<sfmat::Database>&) {
    return project_starfield_object_surface_materials(cdb,requests);
}
std::array<float,4> probe_lit_texel(const DdsTexture&,LitRole,uint32_t,uint32_t,uint32_t) {
    return {.4f,0,0,1}; // test double only; real scalar codec has its own native suite
}
StarfieldLitMaterial detail::project_starfield_layer0_for_export(const FileData& cdb,const StarfieldLitMaterialRequest&,
    const std::shared_ptr<sfmat::Database>&) {
    StarfieldLitMaterial flat;flat.base.source=cdb.source;
    flat.bindings[0]={LitBindingKind::authored_constant,"",{.2f,.3f,.4f,1},{}};
    return flat;
}
DdsTexture read_lit_dds(const FileData& f,LitRole role) {
    if(per_object_projection_proof) {
        check(object_proof.succeeded&&object_proof.nif==nif_seen&&
            object_proof.projected_nif==nif_seen&&object_proof.projected_ordinal==diagnostic_reads&&
            object_proof.object_ordinal==diagnostic_reads&&object_proof.projection_calls==1&&
            batches-object_proof.batch_begin==1&&mesh_decodes==object_proof.mesh_after&&
            mesh_decodes-object_proof.mesh_begin==expected_mesh_decodes,
            "DDS requires this object's completed projection");
    } else {
        check(batches==1,"DDS decode before single batch projection");
        check(mesh_decodes==expected_mesh_decodes,"DDS decode before all mesh/frame decodes");
    }
    roles.push_back(role);
    if(f.bytes.at(0)!=uint8_t(role))throw Error("unsupported_texture_role","typed role mismatch");
    if(per_object_projection_proof)
        object_dds_observations.push_back({nif_seen,diagnostic_reads,mesh_decodes,batches});
    DdsTexture t;t.width=t.height=4;t.mips={{4,4,8,0,1}};t.file=std::make_shared<FileData>(f);
    t.format=role==LitRole::color?TextureFormat::Bc1:role==LitRole::normal?TextureFormat::Bc5Snorm:TextureFormat::Bc4Unorm;return t;
}
}
#ifndef BGS_SCENE_OBJECT_TEST_NO_MAIN
int main() {
    try {
        const auto cdb=file("materials/one.cdb");auto p=reset();const auto out=load(p,*cdb);
        check(diagnostic_reads==1&&p.reads.at("meshes/object.nif")==1,"NIF must be read once");
        check(batches==1&&cdb_seen==cdb.get(),"one batch, original CDB reference");
        check(out.base.surfaces.size()==5&&out.inputs.size()==5,"all retained members required");
        check(out.base.required_files.size()==19&&p.reads.size()==18&&roles.size()==12,"19 real sources, 12 role decodes");
        for(const auto& [name,n]:p.reads)check(n==1,"file cache must span surfaces");
        for(size_t i=0;i<5;++i) {
            check(out.base.surfaces[i].block_index==4+3*i,"raw block order changed");
            check(out.base.surfaces[i].world.m[3]==float(i*10),"serialized transform lost/doubled");
            check(requests_seen[i].logical_material==selected.at(uint32_t(4+3*i)).logical_material,"batch order lost");
            check(requests_seen[i].context.vertex_count==3&&requests_seen[i].context.uv1_count==3&&
                requests_seen[i].context.static_lighting_property,"typed mesh context lost");
            check(out.inputs[i].frames[1].handedness==-1,"frames lost");
        }
        check(out.base.world_bounds.min.x==0&&out.base.world_bounds.max.x==41,"whole-object bounds incorrect");
        check(!out.inputs[0].textures[0]&&!out.base.surfaces[0].diffuse,"constant color fabricated a DDS");
        check(out.inputs[1].textures[0]==out.inputs[2].textures[0],"same DDS and role must share decode");
        check(out.inputs[2].textures[1]==out.inputs[4].textures[1],"normal cache sharing lost");
        const auto json=lit_asset_to_json(out).dump();
        check(json.find("color_transform")!=std::string::npos&&json.find("normal-membership-retained-object")!=std::string::npos,"new typed metadata missing");
        auto legacy_shape=out;for(auto& input:legacy_shape.inputs)input.material.color_transform={};
        check(lit_asset_to_json(legacy_shape).dump().find("color_transform")==std::string::npos,"default-null identity must preserve old JSON shape");
        legacy_shape.inputs[0].material.color_transform.evidence=Json::Object{{"raw_tint",true}};
        check(lit_asset_to_json(legacy_shape).dump().find("color_transform")!=std::string::npos,"new identity with source evidence must serialize");
        auto qualified=reset();
        const auto source_audit=controller_audit_double(1),copy_audit=controller_audit_double(2);
        materials[0].evidence=Json::Object{{"controller_audit",source_audit}};
        materials[1].evidence=Json::Object{{"controller_audit",copy_audit}};
        const auto controller_object=load(qualified,*cdb);
        check(controller_object.inputs.size()==5&&controller_object.base.surfaces.size()==5,
            "qualified projector output must retain the complete object");
        check(has_controller_audit(controller_object.inputs[0].material.evidence,source_audit)&&
            has_controller_audit(controller_object.inputs[1].material.evidence,copy_audit),
            "assembly must retain exact distinct source/reset subtrees while enriching binding evidence");
        for(size_t i=0;i<2;++i) {
            auto enriched=controller_object.inputs[i].material.evidence;
            check(enriched["diffuse_binding_verified"]==Json(true)&&
                enriched["all_required_channel_bindings_verified"]==Json(true),"actual binding enrichment missing");
            check(controller_object.inputs[i].material.base.metadata==enriched&&
                controller_object.base.surfaces[i].material.metadata==enriched,
                "base material metadata must retain the same enriched evidence");
        }
        const auto expected_inputs=expected_public_inputs(qualified,*cdb);
        check(public_inputs_match(controller_object,expected_inputs),
            "public /inputs/ordinal/material_evidence must retain exact controller audit and binding provenance");
        auto lost=controller_object;
        lost.inputs[0].material.evidence=Json::Object{{"diffuse_binding_verified",true},
            {"all_required_channel_bindings_verified",true}};
        lost.evidence["controller_audit"]=source_audit; // Present, but at the WRONG public path.
        check(!has_controller_audit(lost.inputs[0].material.evidence,source_audit)&&
            !public_inputs_match(lost,expected_inputs),"source loss must fail even if exact audit survives elsewhere");
        auto swapped=controller_object;swapped.inputs[0].material.evidence["controller_audit"]=copy_audit;
        swapped.inputs[1].material.evidence["controller_audit"]=source_audit;
        check(!has_controller_audit(swapped.inputs[0].material.evidence,source_audit)&&
            !public_inputs_match(swapped,expected_inputs),"cross-member audit swap must fail the exact public path check");
        check(batches==1&&mesh_decodes==5&&roles.size()==12&&qualified.reads.size()==18,
            "qualified Controller evidence must not bypass mesh or actual DDS admission");
        check(out.evidence.dump().find("\"input_bytes\":19")!=std::string::npos,"distinct inputs must include CDB once");
        check(out.evidence.dump().find("\"geometry_bytes\":780")!=std::string::npos,"Vertex20+Frame28+index32 per surface");
        auto zero=reset();selected[7].nif_root_transform.m[1]=-0.0f;(void)load(zero,*cdb);
        for(const char* reason:{"hidden_geometry","unsupported_controller","unsupported_alpha","unsupported_skin",
                               "unsupported_inline_geometry","missing_geometry_slot","ambiguous_geometry_path"}) {
            auto q=reset();rejected_selection=reason;
            error(reason,[&]{load(q,*cdb);},"qualification",1);
            check(q.reads.size()==1&&batches==0,"all qualifications before any external IO");
        }
        auto disagreement=reset();selected[7].nif_root_transform.m[3]+=1;
        error("binding_mismatch",[&]{load(disagreement,*cdb);},"qualification",1);
        check(disagreement.reads.size()==1,"transform disagreement must precede mesh IO");
        auto slots=reset();selected[7].mesh_slots[0].vertex_count=6;
        error("binding_mismatch",[&]{load(slots,*cdb);},"qualification",1);
        auto nonstatic=reset();selected[7].static_lighting_property=false;
        error("unsupported_feature",[&]{load(nonstatic,*cdb);},"qualification",1);
        check(nonstatic.reads.size()==1,"static admission before external IO");
        auto hidden=reset();retained.geometries[1].flags|=1;
        error("hidden_geometry",[&]{load(hidden,*cdb);},"qualification",1);
        auto negative=reset();selected[7].nif_root_transform.m[0]=-1;retained.geometries[1].serialized_transform.m[0]=-1;
        error("negative_determinant",[&]{load(negative,*cdb);},"qualification",1);
        auto nonfinite=reset();retained.geometries[1].serialized_transform.m[1]=std::numeric_limits<float>::quiet_NaN();
        error("binding_mismatch",[&]{load(nonfinite,*cdb);},"qualification",1);
        auto empty=reset();retained.geometries.clear();error("missing_geometry",[&]{load(empty,*cdb);});
        check(empty.reads.size()==1&&batches==0,"empty root cannot project black success");
        auto missingnif=reset();missingnif.files.erase("meshes/object.nif");
        error("missing_asset",[&]{load(missingnif,*cdb);},"structure-membership");
        check(diagnostic_reads==0&&batches==0,"missing NIF cannot enter typed readers");
        auto badpath=reset();error("unsupported_format",[&]{load_starfield_lit_object(badpath,"textures/not-a-nif.dds",*cdb,2);},"request");
        check(badpath.reads.empty(),"invalid input path must fail before provider IO");
        auto mismatch=reset();meshes["geometries/part1.mesh"].frames.pop_back();
        error("geometry_count_mismatch",[&]{load(mismatch,*cdb);},"mesh",1);check(batches==0,"frames before batch");
        auto cached=reset();retained.geometries[1].mesh_slots[0].logical_mesh="geometries/part0.mesh";
        selected[7].mesh_slots=retained.geometries[1].mesh_slots;
        retained.geometries[1].mesh_slots[0].vertex_count=6;selected[7].mesh_slots[0].vertex_count=6;
        error("geometry_count_mismatch",[&]{load(cached,*cdb);},"mesh",1);
        check(mesh_decodes==1&&batches==0,"cached mesh must recheck binding counts");
        auto sharedmesh=reset();retained.geometries[1].mesh_slots[0].logical_mesh="geometries/part0.mesh";
        selected[7].mesh_slots=retained.geometries[1].mesh_slots;expected_mesh_decodes=4;
        const auto shared=load(sharedmesh,*cdb,{5,18,780});
        check(mesh_decodes==4&&shared.base.required_files.size()==18,"shared decoded mesh must use one physical source");
        check(shared.base.surfaces[0].vertices.data()!=shared.base.surfaces[1].vertices.data()&&
            shared.inputs[0].frames.data()!=shared.inputs[1].frames.data(),"each Surface must hold its own charged payload");
        auto badindex=reset();meshes["geometries/part1.mesh"].mesh.indices[2]=3;
        error("index_out_of_range",[&]{load(badindex,*cdb);},"mesh",1);check(batches==0,"bad index before projection");
        for(const auto* missing:{"geometries/part1.mesh","textures/color1.dds","textures/normal1.dds","textures/rough1.dds"}) {
            auto q=reset();q.files.erase(missing);error("missing_asset",[&]{load(q,*cdb);},{},1);
        }
        auto nofallback=reset();materials[1].bindings[0].evidence=Json::Object{{"replacement_enabled",true}};
        nofallback.files.erase("textures/color1.dds");error("missing_asset",[&]{load(nofallback,*cdb);},"material-bindings",1);
        auto nullfile=reset();nullfile.files["textures/color1.dds"]=nullptr;
        error("missing_asset",[&]{load(nullfile,*cdb);},"material-bindings",1);
        auto fakeconstant=reset();materials[0].base.diffuse_logical="textures/fake.dds";
        error("invalid_lit_binding",[&]{load(fakeconstant,*cdb);},"material-bindings",0);
        auto defaultcolor=reset();materials[0].bindings[0].kind=LitBindingKind::reference_default;
        error("invalid_lit_binding",[&]{load(defaultcolor,*cdb);},"material-bindings",0);
        auto batch=reset();materials[0].evidence=controller_audit_double(1);reject_batch=true;
        // Even a missing FIRST member DDS must not mask a genuinely unsupported
        // SECOND material. All meshes may be read; zero DDS reads is the rule.
        batch.files.erase("textures/normal0.dds");bool published=false;
        const auto rejection=error("unsupported_empty_controller",[&]{(void)load(batch,*cdb);published=true;},"material-projection");
        check(!published&&batches==1&&mesh_decodes==5&&requests_seen.size()==5,
            "bad-second batch must not publish a qualified first-member prefix");
        check(batch.reads.size()==6&&batch.reads.at("meshes/object.nif")==1,
            "material rejection follows one NIF plus all five declared meshes, not zero provider IO");
        for(unsigned i=0;i<5;++i)
            check(batch.reads.at("geometries/part"+std::to_string(i)+".mesh")==1,
                "material rejection must follow every retained mesh exactly once");
        no_dds_reads(batch);
        {
            const auto context=rejection.dump();
            check(context.find("\"request_ordinal\":1")!=std::string::npos&&
                context.find("\"logical_material\":\"materials/part1.mat\"")!=std::string::npos&&
                context.find("\"mapping_count\":1")!=std::string::npos&&
                context.find("\"cause_code\":\"unsupported_empty_controller\"")!=std::string::npos,
                "object rejection must preserve the true second-material cause and request identity");
        }
        auto short_result=reset();short_batch=true;error("invalid_lit_binding",[&]{load(short_result,*cdb);});
        check(short_result.reads.size()==6&&mesh_decodes==5,"short batch result must fail only after complete mesh qualification");
        no_dds_reads(short_result);
        auto wrongrole=reset();materials[1].bindings[4]={LitBindingKind::texture,"textures/rough1.dds",{},Json{}};
        error("unsupported_texture_role",[&]{load(wrongrole,*cdb);},"material-bindings",1);
        check(wrongrole.reads.at("textures/rough1.dds")==1,"roles must share file bytes but not decodes");
        auto alias=reset();materials[2].bindings[0].logical_path="TEXTURES\\COLOR1.DDS";
        materials[2].base.diffuse_logical=materials[2].bindings[0].logical_path;
        const auto aliased=load(alias,*cdb);
        check(aliased.inputs[1].textures[0]==aliased.inputs[2].textures[0]&&roles.size()==12,"normalized role cache must share aliases");
        for(const LitObjectLimits limits:{LitObjectLimits{0,1,1},LitObjectLimits{4097,1,1},LitObjectLimits{1,0,1},LitObjectLimits{1,1,0}}) {
            auto q=reset();error("invalid_arguments",[&]{load(q,*cdb,limits);});check(q.reads.empty(),"invalid limits require zero IO");
        }
        auto surfacecap=reset();error("resource_limit",[&]{load(surfacecap,*cdb,{4,100,10000});});
        check(surfacecap.reads.size()==1,"surface cap before mesh IO");
        auto inputcap=reset();error("resource_limit",[&]{load(inputcap,*cdb,{5,2,10000});},"mesh",0);
        check(mesh_decodes==0,"charge provider-returned bytes before decode");
        auto geometrycap=reset();error("resource_limit",[&]{load(geometrycap,*cdb,{5,100,779});});
        check(mesh_decodes==0,"declared aggregate payload must fit before mesh allocation");
        auto exact=reset();(void)load(exact,*cdb,{5,19,780});
        auto ddscap=reset();error("resource_limit",[&]{load(ddscap,*cdb,{5,7,780});},"material-bindings",0);
        check(roles.empty(),"DDS input byte budget must be charged before role decode");
        auto largecdb=reset();auto large=file("materials/large.cdb");large->bytes.resize(3);
        error("resource_limit",[&]{load(largecdb,*large,{5,2,10000});});check(largecdb.reads.empty(),"CDB charged once before NIF IO");
        std::cout<<"PASS "<<checks<<" retained-object typed-double controls\n";return 0;
    }catch(const std::exception& e){std::cerr<<"FAIL lit object: "<<e.what()<<'\n';return 1;}
}
#endif
