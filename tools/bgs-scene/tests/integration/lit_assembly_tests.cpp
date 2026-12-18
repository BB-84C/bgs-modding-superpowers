// Actual B assembler, typed geometry/mesh/material/DDS module doubles only.
// Do NOT link the actual A parsers or material library into this executable.
// Real CDB/DDS/wire acceptance belongs to the parent's separate integration run.
#include "bgs_scene/lit_asset.hpp"
#include "bgs_scene/starfield_geometry.hpp"
#include <functional>
#include <iostream>
#include <map>

using namespace bgs::scene;
namespace {
StarfieldGeometryBinding binding;
StarfieldShadingMesh shading;
StarfieldLitMaterial material;
StarfieldBaseMapContext seen_context;
const FileData* seen_cdb{};
unsigned checks{},projections{};
std::vector<LitRole> roles;
void check(bool ok,const char* why) {++checks;if(!ok)throw std::runtime_error(why);}
std::shared_ptr<FileData> file(std::string logical,uint8_t tag=0) {
    auto out=std::make_shared<FileData>();out->bytes={tag};
    // Memory provider never opens/writes this evidence-only relative path.
    out->source={logical,path_from_utf8("memory/"+logical),out->bytes.size(),sha256(out->bytes)};return out;
}
struct Provider final:ResourceProvider {
    std::map<std::string,std::shared_ptr<const FileData>> files;
    std::map<std::string,unsigned> reads;
    std::shared_ptr<const FileData> read(std::string_view logical) override {
        auto path=normalize_logical_path(logical);++reads[path];
        auto found=files.find(path);if(found==files.end())throw Error("missing_asset","memory dependency absent");return found->second;
    }
    std::string scope() const override {return "in-memory typed module doubles";}
};
Provider reset() {
    binding={};binding.geometry_block=12;binding.mesh_slot=0;binding.shader_block=14;
    binding.name="selected-lit-control";binding.logical_material="materials/control/lit.mat";
    binding.mesh_slots[0]={true,3,3,64,"geometries/control.mesh"};binding.static_lighting_property=true;
    binding.nif_root_transform.m[3]=10;
    shading={};shading.mesh.vertices={{{0,0,0},{0,0}},{{1,0,0},{1,0}},{{0,1,0},{0,1}}};
    shading.mesh.indices={0,1,2};shading.mesh.uv1_count=3;
    shading.frames={{{0,0,1},{1,0,0},1},{{0,0,1},{1,0,0},-1},{{0,0,1},{1,0,0},1}};
    shading.evidence=Json::Object{{"typed_wire_control",true}};
    material={};material.base.diffuse_logical="textures/control/color.dds";
    material.bindings[0]={LitBindingKind::texture,"textures/control/color.dds",{},Json::Object{{"raw",true}}};
    material.bindings[1]={LitBindingKind::texture,"textures/control/normal.dds",{},Json::Object{{"raw",true}}};
    material.bindings[2]={LitBindingKind::texture,"textures/control/rough.dds",{},Json::Object{{"raw",true}}};
    material.bindings[3]={LitBindingKind::authored_constant,"",{1,1,1,1},Json::Object{{"enabled_white",true}}};
    material.bindings[4]={LitBindingKind::reference_default,"",{1,1,1,1},Json::Object{{"reference_default",true}}};
    material.normal_strength=0.33f;material.evidence=Json::Object{{"reference-not-game",true}};
    projections=0;seen_cdb=nullptr;roles.clear();
    Provider p;p.files.emplace("meshes/control.nif",file("meshes/control.nif"));
    p.files.emplace("geometries/control.mesh",file("geometries/control.mesh"));
    p.files.emplace("textures/control/color.dds",file("textures/control/color.dds",0));
    p.files.emplace("textures/control/normal.dds",file("textures/control/normal.dds",1));
    p.files.emplace("textures/control/rough.dds",file("textures/control/rough.dds",2));return p;
}
void error(std::string_view code,const std::function<void()>& fn) {
    try {fn();}catch(const Error& e){check(e.code()==code,"wrong assembler error");return;}throw std::runtime_error("expected assembler rejection");
}
}
namespace bgs::scene {
StarfieldGeometryBinding read_starfield_geometry_binding(const FileData& input,uint32_t block,uint32_t slot,bool,const FileData*,const std::map<std::string,Mat4>*) {
    check(block==12&&slot==0,"explicit selector lost");auto out=binding;out.source=input.source;return out;
}
Json starfield_geometry_binding_to_json(const StarfieldGeometryBinding& b) {return Json::Object{{"geometry_block",b.geometry_block},{"mesh_slot",b.mesh_slot}};}
StarfieldShadingMesh read_starfield_shading_mesh(const FileData& input) {auto out=shading;out.mesh.source=input.source;return out;}
StarfieldLitMaterial project_starfield_lit_material(const FileData& cdb,std::string_view name,const StarfieldBaseMapContext& context) {
    ++projections;seen_cdb=&cdb;seen_context=context;check(name==binding.logical_material,"wrong selected material");
    auto out=material;out.base.source=cdb.source;return out;
}
std::array<float,4> probe_lit_texel(const DdsTexture&,LitRole,uint32_t,uint32_t,uint32_t) {
    throw std::runtime_error("strict fixture must not use scalar-color fallback");
}
DdsTexture read_lit_dds(const FileData& input,LitRole role) {
    roles.push_back(role);
    // This typed double deliberately uses the bytes, never a filename suffix.
    if(input.bytes.size()!=1||input.bytes[0]!=uint8_t(role))throw Error("unsupported_texture_role","wrong role test payload");
    DdsTexture out;out.width=out.height=4;out.mips={{4,4,8,0,1}};
    out.file=std::make_shared<FileData>(input);return out;
}
}
int main() {
    try {
        auto cdb=file("materials/one.cdb");auto p=reset();auto out=load_starfield_lit_geometry(p,"meshes/control.nif",*cdb,12,0);
        check(out.base.game=="starfield"&&out.base.nif.sha256==p.files.at("meshes/control.nif")->source.sha256,"one actual NIF identity");
        check(out.base.surfaces.size()==1&&out.inputs.size()==1,"inputs must align with actual NIF surfaces");
        check(out.base.required_files.size()==6&&p.reads.size()==5,"NIF/mesh/CDB/three DDS only, no constant files");
        for(const auto& [name,count]:p.reads)check(count==1,"provider file cache missed");
        check(projections==1&&seen_cdb==cdb.get(),"CDB must cross one typed projector seam without copies/inspection");
        check(seen_context.vertex_count==3&&seen_context.uv1_count==3&&seen_context.static_lighting_property,"typed mesh context lost");
        check(roles==std::vector<LitRole>{LitRole::color,LitRole::normal,LitRole::roughness},"DDS roles/order lost");
        check(out.base.surfaces[0].diffuse==out.inputs[0].textures[0],"base.diffuse must share textures[0]");
        check(out.inputs[0].textures[1]->file==p.files.at("textures/control/normal.dds"),"decoded DDS must retain original provider file, not copy identity");
        check(!out.inputs[0].textures[3]&&!out.inputs[0].textures[4],"constants must not fabricate textures");
        check(out.inputs[0].frames[1].handedness==-1&&out.base.world_bounds.min.x==10,"typed frame or NIF-root bounds lost");
        check(out.inputs[0].material.normal_strength==0.33f&&out.inputs[0].material.bindings[3].constant[0]==1,"authored values changed by assembly");
        auto json=lit_asset_to_json(out).dump();check(json.find("reference-not-game")!=std::string::npos&&json.find("authored_constant")!=std::string::npos&&json.find("reference_default")!=std::string::npos,"serializer loses source/kind/scope");
        for(const auto* missing:{"meshes/control.nif","geometries/control.mesh","textures/control/color.dds","textures/control/normal.dds","textures/control/rough.dds"}) {
            auto fail=reset();fail.files.erase(missing);error("missing_asset",[&]{load_starfield_lit_geometry(fail,"meshes/control.nif",*cdb,12,0);});
        }
        auto replacement=reset();material.bindings[1].evidence=Json::Object{{"replacement_enabled",true}};replacement.files.erase("textures/control/normal.dds");
        error("missing_asset",[&]{load_starfield_lit_geometry(replacement,"meshes/control.nif",*cdb,12,0);});
        auto mismatch=reset();mismatch.files["textures/control/normal.dds"]=file("textures/control/normal.dds",2);
        error("unsupported_texture_role",[&]{load_starfield_lit_geometry(mismatch,"meshes/control.nif",*cdb,12,0);});
        for(bool vertices:{true,false}) {auto counts=reset();if(vertices)binding.mesh_slots[0].vertex_count=4;else binding.mesh_slots[0].index_count=6;
            error("geometry_count_mismatch",[&]{load_starfield_lit_geometry(counts,"meshes/control.nif",*cdb,12,0);});check(projections==0,"count validation must precede CDB projection");}
        auto frames=reset();shading.frames.pop_back();error("geometry_count_mismatch",[&]{load_starfield_lit_geometry(frames,"meshes/control.nif",*cdb,12,0);});check(projections==0,"frame count before CDB");
        auto nonstatic=reset();binding.static_lighting_property=false;error("unsupported_feature",[&]{load_starfield_lit_geometry(nonstatic,"meshes/control.nif",*cdb,12,0);});
        auto negative=reset();binding.nif_root_transform.m[0]=-1;error("negative_determinant",[&]{load_starfield_lit_geometry(negative,"meshes/control.nif",*cdb,12,0);});
        auto slot=reset();error("invalid_arguments",[&]{load_starfield_lit_geometry(slot,"meshes/control.nif",*cdb,12,1);});check(slot.reads.empty(),"invalid slot must fail before IO");
        auto null=reset();null.files["textures/control/rough.dds"]=nullptr;error("missing_asset",[&]{load_starfield_lit_geometry(null,"meshes/control.nif",*cdb,12,0);});
        // Same path, different role: one byte read but two role-qualified decodes.
        auto cached=reset();material.bindings[4]={LitBindingKind::texture,"textures/control/rough.dds",{},Json{}};
        error("unsupported_texture_role",[&]{load_starfield_lit_geometry(cached,"meshes/control.nif",*cdb,12,0);});
        check(cached.reads.at("textures/control/rough.dds")==1&&roles.back()==LitRole::occlusion,"role must be part of decoded cache key");
        std::cout<<"PASS "<<checks<<" lit assembler controls (typed doubles; no real A parsers)\n";return 0;
    }catch(const std::exception& e){std::cerr<<"FAIL lit assembler: "<<e.what()<<'\n';return 1;}
}
