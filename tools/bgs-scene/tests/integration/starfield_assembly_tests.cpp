// Assembler-only controls. The three typed module seams are test doubles;
// DDS bytes use the real decoder. Real BS173/CDB/mesh acceptance is separate.
#include "bgs_scene/starfield_geometry.hpp"
#include "bgs_scene/starfield_material.hpp"
#include "bgs_scene/starfield_mesh.hpp"
#include <functional>
#include <iostream>
#include <map>

using namespace bgs::scene;
namespace {
StarfieldGeometryBinding binding;
StarfieldMesh mesh;
StarfieldBaseMap projection;
StarfieldBaseMapContext seen_context;
const FileData* seen_cdb{};
const uint8_t* seen_bytes{};
std::string seen_material;
unsigned checks{}, projection_calls{};
void check(bool value,const char* why) {++checks;if(!value)throw std::runtime_error(why);}
void word(std::vector<uint8_t>& raw,size_t at,uint32_t value) {
    for(unsigned i=0;i<4;++i)raw.at(at+i)=uint8_t(value>>(8*i));
}
std::shared_ptr<FileData> file(std::string logical,std::vector<uint8_t> raw={1,2,3}) {
    auto f=std::make_shared<FileData>();f->bytes=std::move(raw);
    // Evidence-only names: this provider and assembler never write these paths.
    f->source={logical,path_from_utf8("memory/"+logical),f->bytes.size(),sha256(f->bytes)};return f;
}
std::shared_ptr<FileData> dds() {
    std::vector<uint8_t> raw(156);raw[0]='D';raw[1]='D';raw[2]='S';raw[3]=' ';
    word(raw,4,124);word(raw,8,0x81007);word(raw,12,4);word(raw,16,4);word(raw,20,8);
    word(raw,76,32);word(raw,80,4);word(raw,84,0x30315844);word(raw,108,0x1000);
    word(raw,128,72);word(raw,132,3);word(raw,140,1);raw[148]=0x00;raw[149]=0xf8;
    return file("textures/control/color.dds",std::move(raw));
}
struct Provider final:ResourceProvider {
    std::map<std::string,std::shared_ptr<const FileData>> files;
    std::map<std::string,unsigned> reads;
    std::shared_ptr<const FileData> read(std::string_view path) override {
        auto name=normalize_logical_path(path);++reads[name];auto it=files.find(name);
        if(it==files.end())throw Error("missing_asset","synthetic dependency missing");return it->second;
    }
    std::string scope() const override {return "in-memory assembler control; no VFS claim";}
};
Provider reset() {
    binding={};binding.geometry_block=12;binding.mesh_slot=2;binding.shader_block=14;
    binding.name="selected-control";binding.logical_material="materials/control/selected.mat";
    binding.mesh_slots[2]={true,3,3,64,"geometries/control.mesh"};binding.static_lighting_property=true;
    binding.nif_root_transform.m[3]=10;binding.metadata=Json::Object{{"unselected_draws",Json::Array{20}}};
    mesh={};mesh.vertices={{{0,0,0},{0,0}},{{1,0,0},{1,0}},{{0,1,0},{0,1}}};mesh.indices={0,1,2};
    mesh.uv1_count=3;mesh.uv2_count=0;mesh.color_count=0;mesh.metadata=Json::Object{{"raw_control",true}};
    projection={};projection.material.diffuse_logical="textures/control/color.dds";
    projection.material.root_template="checked-reference-base-map-v1";
    projection.evidence=Json::Object{{"diffuse_binding_verified",false},{"raw_default_authority","control"}};
    seen_cdb=nullptr;seen_bytes=nullptr;projection_calls=0;
    Provider p;p.files.emplace("meshes/control.nif",file("meshes/control.nif"));
    p.files.emplace("geometries/control.mesh",file("geometries/control.mesh"));
    p.files.emplace("textures/control/color.dds",dds());return p;
}
void error(std::string_view code,const std::function<void()>& action) {
    try{action();}catch(const Error& e){check(e.code()==code,"wrong typed error");return;}
    throw std::runtime_error("expected typed assembly error");
}
}
namespace bgs::scene {
StarfieldGeometryBinding read_starfield_geometry_binding(const FileData& input,uint32_t block,uint32_t slot,bool,const FileData*,const std::map<std::string,Mat4>*) {
    check(block==12&&slot==2,"caller selector lost/defaulted");auto out=binding;out.source=input.source;return out;
}
Json starfield_geometry_binding_to_json(const StarfieldGeometryBinding& value) {
    return Json::Object{{"geometry_block",value.geometry_block},{"mesh_slot",value.mesh_slot},{"metadata",value.metadata}};
}
StarfieldMesh read_starfield_mesh(const FileData& input) {auto out=mesh;out.source=input.source;return out;}
StarfieldBaseMap project_starfield_base_map(const FileData& input,std::string_view name,const StarfieldBaseMapContext& context) {
    ++projection_calls;seen_cdb=&input;seen_bytes=input.bytes.data();seen_material=name;seen_context=context;
    auto out=projection;out.material.source=input.source;out.material.metadata=out.evidence;return out;
}
}
int main() {
    try {
        auto cdb=file("one.cdb");auto p=reset();
        auto result=load_starfield_geometry(p,"meshes/control.nif",*cdb,12,2);
        check(result.game=="starfield"&&result.surfaces.size()==1,"selected surface count");
        check(result.required_files.size()==4,"four actual dependencies required");
        check(result.required_files[0].sha256==p.files.at("meshes/control.nif")->source.sha256,"NIF source");
        check(result.required_files[1].sha256==p.files.at("geometries/control.mesh")->source.sha256,"mesh source");
        check(result.required_files[2].sha256==cdb->source.sha256,"CDB source");
        check(result.required_files[3].sha256==p.files.at("textures/control/color.dds")->source.sha256,"DDS source");
        check(p.reads.size()==3,"no unrelated resource lookup");for(auto& [name,count]:p.reads)check(count==1,"resource reopened");
        check(seen_cdb==cdb.get()&&seen_bytes==cdb->bytes.data(),"CDB was copied");
        check(projection_calls==1&&seen_material==binding.logical_material,"material query binding");
        check(seen_context.vertex_count==3&&seen_context.uv1_count==3&&seen_context.uv2_count==0&&seen_context.color_count==0&&seen_context.static_lighting_property,"typed context not forwarded");
        const auto& surface=result.surfaces.front();
        check(surface.block_index==12&&surface.world.m[3]==10,"selected NIF-root transform lost");
        check(surface.indices==mesh.indices&&surface.vertices.size()==3,"source arrays changed");
        check(result.world_bounds.valid&&result.world_bounds.min.x==10&&result.world_bounds.max.x==11,"NIF-root bounds");
        check(surface.diffuse&&surface.diffuse->file.get()==p.files.at("textures/control/color.dds").get(),"DDS file ownership/identity");
        check(surface.diffuse->header_bytes==148&&surface.diffuse->dxgi_format==72,"DX10 header identity");
        check(surface.material.metadata.dump().find("\"diffuse_binding_verified\":true")!=std::string::npos,"successful bind not evidenced");
        check(result.metadata.dump().find("\"whole_weapon_claim\":false")!=std::string::npos,"whole weapon claim");
        for(const auto& name:{"meshes/control.nif","geometries/control.mesh","textures/control/color.dds"}) {
            auto missing=reset();missing.files.erase(name);error("missing_asset",[&]{load_starfield_geometry(missing,"meshes/control.nif",*cdb,12,2);});
        }
        auto counts=reset();binding.mesh_slots[2].vertex_count=4;
        error("geometry_count_mismatch",[&]{load_starfield_geometry(counts,"meshes/control.nif",*cdb,12,2);});
        check(projection_calls==0,"material evaluated before mesh count validation");
        counts=reset();binding.mesh_slots[2].index_count=6;
        error("geometry_count_mismatch",[&]{load_starfield_geometry(counts,"meshes/control.nif",*cdb,12,2);});
        auto bad=reset();bad.files["textures/control/color.dds"]=file("textures/control/color.dds",{0});
        error("malformed_input",[&]{load_starfield_geometry(bad,"meshes/control.nif",*cdb,12,2);});
        check(projection.evidence.dump().find("\"diffuse_binding_verified\":false")!=std::string::npos,"failed DDS mutated module projection");
        auto context=reset();binding.static_lighting_property=false;
        error("unsupported_feature",[&]{load_starfield_geometry(context,"meshes/control.nif",*cdb,12,2);});
        auto negative=reset();binding.nif_root_transform.m[0]=-1;
        error("negative_determinant",[&]{load_starfield_geometry(negative,"meshes/control.nif",*cdb,12,2);});
        auto absent=reset();binding.mesh_slots[2].present=false;
        error("missing_geometry_slot",[&]{load_starfield_geometry(absent,"meshes/control.nif",*cdb,12,2);});
        auto null=reset();null.files["geometries/control.mesh"]=nullptr;
        error("missing_asset",[&]{load_starfield_geometry(null,"meshes/control.nif",*cdb,12,2);});
        std::cout<<"{\"ok\":true,\"assembler_checks\":"<<checks<<",\"module_seams\":\"synthetic typed doubles; real DDS decoder\"}\n";
        return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
