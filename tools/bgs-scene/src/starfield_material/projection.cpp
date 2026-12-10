#include "internal.hpp"
#include <algorithm>
#include <cmath>
#include <deque>

namespace bgs::scene::sfmat {
namespace {
Node child(const Node& n,size_t i) {return n&&i<n->children.size()?n->children[i]:Node{};}
struct LinkSpec { std::string_view name,source,required,role; unsigned slots; };
constexpr LinkSpec link_specs[]{
    {"BSMaterial::LayerID","LayeredMaterial","Layer","layer",6},
    {"BSMaterial::BlenderID","LayeredMaterial","Blender","blender",5},
    {"BSMaterial::LODMaterialID","LayeredMaterial","LayeredMaterial","lod_material",3},
    {"BSMaterial::MaterialID","Layer","Material","material",65536},
    {"BSMaterial::TextureSetID","Material","TextureSet","texture_set",65536},
    {"BSMaterial::UVStreamID","Layer|Blender","UVStream","uv_stream",65536}
};
}
Graph graph(const Database& db,const Replay& r,uint32_t target) {
    Graph g;std::deque<uint32_t> queue{target};
    while(!queue.empty()) {
        auto id=queue.front();queue.pop_front();if(!g.visited.insert(id).second) continue;
        check(g.visited.size()<=max_selected,"cdb_budget","typed link closure");
        if(!r.states.contains(id)) {g.needed.insert(id);continue;}
        auto typ=db.type(id);
        auto link=[&](const Component& c,const Node& n,std::string_view role,std::string_view required,bool permitted) {
            Link l{id,0,0,c.slot,c.name,std::string(role),std::string(required),{}, {},n};
            if(!permitted) l.status="ignored_source_type_or_slot";
            else {
                check(n&&n->kind=="db_id","bad_typed_link","material link is missing its typed ID field");
                l.raw_target=uint32_t(std::get<uint64_t>(n->scalar));
                if(!l.raw_target) l.status="null";
                else {
                    l.actual=db.type(l.raw_target);
                    check(l.actual==required,"bad_typed_link","material ID resolves to missing/wrong terminal type");
                    l.target=l.raw_target;l.status="linked";queue.push_back(l.target);
                }
            } g.links.push_back(std::move(l));
        };
        for(const auto& c:r.states.at(id).components) {
            for(const auto& spec:link_specs) if(c.name==spec.name) {
                bool source=typ==spec.source||(spec.source=="Layer|Blender"&&(typ=="Layer"||typ=="Blender"));
                link(c,child(c.value,0),spec.role,spec.required,source&&c.slot<spec.slots);
            }
            if(typ=="LayeredMaterial"&&(c.name=="BSMaterial::AlphaSettingsComponent"||c.name=="BSMaterial::DetailBlenderSettingsComponent")) {
                bool detail=c.name=="BSMaterial::DetailBlenderSettingsComponent";
                auto inner=detail?child(c.value,0):c.value; auto n=child(child(inner,detail?2:4),0);
                // A null raw child is absent, not an observed zero ID.
                if(n) link(c,n,detail?"detail_uv_stream":"alpha_uv_stream","UVStream",true);
            }
        }
    } return g;
}
Json graph_json(const Graph& g) {
    Json::Array nodes,needed,links;for(auto id:g.visited) nodes.emplace_back(id);for(auto id:g.needed) needed.emplace_back(id);
    for(const auto& l:g.links) links.push_back(Json::Object{{"source_db_id",l.source},{"class_name",l.name},{"slot",l.slot},{"role",l.role},{"required_target_type",l.required},{"actual_target_type",l.actual.empty()?Json():Json(l.actual)},{"status",l.status},{"raw_target_db_id",l.status=="ignored_source_type_or_slot"?Json():Json(l.raw_target)},{"target_db_id",l.target?Json(l.target):Json()},{"origin",l.value?origin_json(l.value->origin):Json()}});
    return Json::Object{{"visited_db_ids",std::move(nodes)},{"needed_db_ids",std::move(needed)},{"links",std::move(links)},{"authority","typed ID dispatch and full terminal identity; containment tails do not define slots"}};
}
std::string texture_path(std::string_view raw) {
    // FileBuffer::readPath:188-227, pinned 380631a4, supplemental snapshot.
    // readString's C-string boundary precedes path folding; suffix APPENDS only.
    std::string s(raw.substr(0,raw.find('\0'))); if(s.empty()) return s;
    for(char& c:s) {if(c>='A'&&c<='Z') c+=32;else if(c=='\\') c='/';}
    size_t p=0;bool found=false;
    while(p<=s.size()) {if(s.compare(p,9,"textures/")==0) {s.erase(0,p);found=true;break;}auto slash=s.find('/',p);if(slash==std::string::npos) break;p=slash+1;}
    if(!found) s.insert(0,"textures/");if(!s.ends_with(".dds")) s+=".dds";return s;
}
uint32_t packed_color(const std::array<float,4>& channels) {
    // common.hpp:102-110,124-128 and matcomps.cpp readColor: normalized
    // float * 255, clamp, reference nearest-even policy; 0xAABBGGRR.
    // Explicit tie handling does not depend on the caller's floating-point mode.
    uint32_t packed=0;
    for(size_t i=0;i<4;++i) {
        check(std::isfinite(channels[i]),"nonfinite_projection","nonfinite color has no finite packed candidate");
        float scaled=channels[i]*255.0f;scaled=std::clamp(scaled,0.0f,255.0f);
        auto lo=uint32_t(std::floor(scaled));float fraction=scaled-float(lo);
        auto rounded=lo+uint32_t(fraction>0.5f||(fraction==0.5f&&(lo&1))); packed|=rounded<<(8*i);
    } return packed;
}
Json derived_json(const Database& db,const Replay& r,const Graph& g) {
    Json::Array textures,replacements,uv_defaults,blender_defaults;
    for(auto id:g.visited) {
        auto typ=db.type(id); const auto& state=r.states.at(id);
        if(typ=="UVStream") uv_defaults.push_back(Json::Object{{"db_id",id},{"scale",Json::Array{1,1}},{"offset",Json::Array{0,0}},{"channel",1},{"address_mode",0},{"authority","reference-derived constructor defaults, NOT observed"},{"source","material.cpp:128-133 at 380631a4"}});
        if(typ=="Blender") blender_defaults.push_back(Json::Object{{"db_id",id},{"uv_stream",Json()},{"texture_path",""},{"texture_replacement",0xffffffffU},{"texture_replacement_enabled",false},{"blend_mode",0},{"color_channel",0},{"float_params",Json::Array{0.5,0.5,0.5,1.0,1.0}},{"bool_params",Json::Array{true,true,true,true,true,false,true,false}},{"authority","reference-derived constructor defaults, NOT observed"},{"source","material.cpp:71-92 at 380631a4"},{"not_applied_to_raw_components",true}});
        if(typ!="TextureSet"&&typ!="Blender") continue;
        std::map<uint16_t,const Component*> paths;
        for(const auto& c:state.components) {
            if(typ=="TextureSet"&&c.slot>=21) continue;
            if(c.name=="BSMaterial::MRTextureFile"||c.name=="BSMaterial::TextureFile") {
                auto n=child(c.value,0);
                check(n&&n->kind=="string","unsupported_selected_projection","texture path field is not String");
                auto prior=paths.find(c.slot);
                if(prior!=paths.end()&&c.name!="BSMaterial::MRTextureFile"&&!child(prior->second->value,0)->c_string.empty()) continue;
                paths[c.slot]=&c;
            }
            if(c.name=="BSMaterial::TextureReplacement") {
                auto enabled=child(c.value,0),color=child(c.value,1);
                Json item=Json::Object{{"db_id",id},{"slot",c.slot},{"enabled_value",value_json(db,enabled)},{"raw_color",value_json(db,color)},{"authority","source-policy numeric candidate, separate from enabled/application"},{"source","matcomps.cpp:1447-1470; common.hpp:102-128 at 380631a4"}};
                auto vector=child(color,0); // BSMaterial::Color.Value is XMFLOAT4.
                std::array<float,4> rgba{};bool available=color&&color->name=="BSMaterial::Color"&&vector&&vector->name=="XMFLOAT4"&&vector->children.size()==4;
                for(size_t i=0;i<4&&available;++i) {auto n=child(vector,i);available=n&&n->nonfinite.empty()&&std::holds_alternative<double>(n->scalar);if(available) rgba[i]=float(std::get<double>(n->scalar));}
                if(available) {item["packed_rgba8_candidate"]=packed_color(rgba);item["candidate_state"]="finite nearest-even reference policy; 0xAABBGGRR";}
                else {item["packed_rgba8_candidate"]=Json();item["candidate_state"]="unavailable: missing/nonfinite/unsupported color shape";}
                item["applied"]=false; replacements.push_back(std::move(item));
            }
        }
        for(const auto& [slot,c]:paths) {
            auto n=child(c->value,0);auto path=texture_path(n->c_string);
            // CDB strings are byte strings. Path projection must still be legal JSON.
            check(is_valid_utf8(path),"unsupported_selected_projection","normalized texture path is not UTF-8; raw bytes retained by typed decoder");
            textures.push_back(Json::Object{{"db_id",id},{"slot",slot},{"object_type",typ},{"class_name",c->name},{"raw_path",std::get<std::string>(n->scalar)},{"source_value",value_json(db,n)},{"normalized_path",path},{"policy","source C-string; ASCII lower/slash; textures/ component boundary; append .dds only"},{"source","filebuf.cpp:188-227 at 380631a4"}});
        }
    }
    return Json::Object{{"textures",std::move(textures)},{"replacements",std::move(replacements)},{"uv_constructor_references",std::move(uv_defaults)},{"blender_constructor_references",std::move(blender_defaults)},{"full_shader_evaluation",false},{"json_overrides_applied",false},{"vfs_winner_resolved",false}};
}
}
