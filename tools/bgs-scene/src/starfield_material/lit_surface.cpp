#include "lit_surface_internal.hpp"
#include "../export/export_profile.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>

// A bounded Starfield adapter, not a second CDB parser/material graph. Every
// value comes from the existing typed replay; JSON is owned output evidence.
namespace bgs::scene::sfmat::lit_surface {
namespace {
constexpr std::string_view controller="BSBind::ControllerComponent";
constexpr std::string_view reference="NifSkope 380631a408c54f82bfbd70786c75e8bfa4945ecb";
Node child(const Node& n,size_t i) {return n&&i<n->children.size()?n->children[i]:Node{};}
bool named(std::string_view name,std::initializer_list<std::string_view> names) {return std::find(names.begin(),names.end(),name)!=names.end();}
struct Projection {
    Database& db;const StarfieldLitMaterialRequest& request;uint32_t root;
    std::set<uint32_t> selected;Replay evaluated;Json::Array decisions,links,unconsumed;
    size_t evidence_units=0;
    explicit Projection(Database& database,const StarfieldLitMaterialRequest& r):db(database),request(r),root(find_material_target(db,normalize_logical_path(r.logical_material))) {}
    [[noreturn]] void fail(std::string_view why,uint32_t owner=0,std::string_view dependency={},const Node& raw={}) const {
        throw Error("unsupported_starfield_two_layer_material",std::string(why),Json::Object{{"logical_material",request.logical_material},
            {"target_db_id",root},{"owner_db_id",owner},{"dependency",dependency},{"source_sha256",db.input.source.sha256},{"raw_value",value_json(db,raw)}});
    }
    void need(bool ok,std::string_view why,uint32_t owner=0,std::string_view dependency={},const Node& raw={}) const {if(!ok)fail(why,owner,dependency,raw);}
    void retain(const Node& raw={}) {
        // Same retained-node/provenance unit ceiling as typed.cpp, not a new
        // input/heap limit or instance budget. Charge before owned JSON copies.
        const auto units=1+retained_units(raw);check(units<=1000000-evidence_units,"cdb_budget","two-layer retained projection evidence budget");evidence_units+=units;
    }
    void fact(std::string_view field,Json effective,const Node& raw,std::string_view source) {
        retain(raw);
        const auto authority=!raw?"constructor-reference-not-observed":raw->state!="local_observed"?"typed reset/no scalar wire write; NOT observed":raw->inheritance.empty()?"observed-local":"observed-inherited";
        decisions.push_back(Json::Object{{"field",field},{"effective",std::move(effective)},{"authority",authority},
            {"raw_state",raw?raw->state:"absent/raw-null; no handler write"},{"raw",value_json(db,raw)},{"reference_source",source}});
    }
    void ignored(uint32_t id,const Component& c,std::string_view why) {
        retain(c.value);
        unconsumed.push_back(Json::Object{{"owner_db_id",id},{"class_name",c.name},{"slot",c.slot},{"reason",why},
            {"payload_state",c.payload_skipped?"unconsumed; NOT defaulted":"typed source; handler does not write this owner"},{"raw",value_json(db,c.value)}});
    }
    bool consume(const Event& e,bool selection_only) const {
        if(e.name==controller||e.name=="BSComponentDB::CTName")return true;
        if(selection_only)return named(e.name,{"BSMaterial::LayerID","BSMaterial::BlenderID","BSMaterial::ShaderModelComponent"});
        // Unknown components are retained structurally then rejected by owner
        // classification; they can never become silently defaulted values.
        return named(e.name,{"BSMaterial::LayerID","BSMaterial::BlenderID","BSMaterial::ShaderModelComponent","BSMaterial::ShaderRouteComponent",
            "BSMaterial::ParamBool","BSMaterial::AlphaSettingsComponent","BSMaterial::DecalSettingsComponent",
            "BSMaterial::LayeredEmissivityComponent","BSMaterial::EmissiveSettingsComponent","BSMaterial::TranslucencySettingsComponent",
            "BSMaterial::VegetationSettingsComponent","BSMaterial::DetailBlenderSettingsComponent","BSMaterial::MaterialID","BSMaterial::TextureSetID",
            "BSMaterial::UVStreamID","BSMaterial::Color","BSMaterial::MaterialOverrideColorTypeComponent","BSMaterial::FlipbookComponent",
            "BSMaterial::TextureFile","BSMaterial::MRTextureFile","BSMaterial::TextureReplacement","BSMaterial::MaterialParamFloat",
            "BSMaterial::BlendModeComponent","BSMaterial::BlendParamFloat","BSMaterial::ColorChannelTypeComponent",
            "BSMaterial::Scale","BSMaterial::Offset","BSMaterial::Channel","BSMaterial::TextureAddressModeComponent"});
    }
    State object(uint32_t id,std::string_view expected,bool selection_only=false) {
        need(db.has(id)&&db.type(id)==expected,"missing/wrong full terminal identity",id,expected);
        const auto before=selected.size();db.add_bases(id,selected);
        if(selected.size()!=before)evaluated=replay(db,selected,db.events(selected),[&](const Event& e){return consume(e,selection_only);},ReplayProfile::empty_controller_static_v2);
        return evaluated.states.at(id); // immutable nodes remain owned across refresh
    }
    bool boolean(const Node& n,bool prior,std::string_view label) {
        if(n) {need(n->ref==0xffffff10U&&std::holds_alternative<bool>(n->scalar),"Bool dependency has wrong typed schema",0,label,n);prior=std::get<bool>(n->scalar);}
        fact(label,prior,n,"matcomps.cpp readBool/ordered owner-specific handler");return prior;
    }
    float number(const Node& n,float prior,std::string_view label,bool clamp=false) {
        if(n) {
            need(n->ref==0xffffff11U&&n->nonfinite.empty()&&std::holds_alternative<double>(n->scalar),"Float dependency is nonfinite or has wrong typed schema",0,label,n);
            prior=float(std::get<double>(n->scalar));need(std::isfinite(prior),"nonfinite f32 dependency",0,label,n);
            if(clamp)prior=std::clamp(prior,0.0f,1.0f);
        }
        fact(label,prior,n,clamp?"matcomps.cpp:261-274 finite Float then min(n>0?n:0,1)":"typed Float; reference constructor retained for raw-null");return prior;
    }
    std::string text(const Node& n,std::string prior,std::string_view label) {
        if(n) {need(n->kind=="string"&&is_valid_utf8(n->c_string),"String dependency has wrong typed schema/encoding",0,label,n);prior=n->c_string;}
        fact(label,prior,n,"typed source C-string; constructor retained for raw-null");return prior;
    }
    unsigned enumeration(const Node& n,unsigned prior,std::initializer_list<std::string_view> values,std::string_view label) {
        if(n) {const auto value=text(n,"",label);auto it=std::find(values.begin(),values.end(),value);need(it!=values.end(),"unknown active source enum",0,label,n);prior=unsigned(it-values.begin());}
        else fact(label,prior,{},"reference constructor enum; NOT source-observed");return prior;
    }
    uint32_t link(const Node& n,uint32_t prior,std::string_view expected,uint32_t owner,std::string_view label) {
        if(n) {
            need(n->kind=="db_id"&&n->name=="BSComponentDB2::ID"&&std::holds_alternative<uint64_t>(n->scalar),"link is not a typed BSComponentDB2::ID",owner,label,n);
            prior=uint32_t(std::get<uint64_t>(n->scalar));
            need(!prior||(db.has(prior)&&db.type(prior)==expected),"typed link resolves to missing/wrong terminal",owner,label,n);
        }
        retain(n);links.push_back(Json::Object{{"owner_db_id",owner},{"role",label},{"required_terminal_type",expected},{"effective_target_db_id",prior},
            {"write_state",n?"typed handler input; zero/reset distinct from absent":"absent/raw-null: no handler write"},{"raw",value_json(db,n)}});return prior;
    }
    bool metadata(uint32_t owner,const Component& c) {
        if(c.name==controller) {
            need(!c.payload_skipped&&c.value&&(c.value->kind=="qualified-empty-controller"||c.value->kind=="reference-unapplied-controller-default"),"unqualified Controller",owner,c.name,c.value);
            (void)value_json(db,c.value);return true;
        }
        if(c.name==directory_component) {
            need(c.value&&c.value->kind=="opaque-directory"&&bool(c.value->opaque_directory),"Directory failed structural qualification",owner,c.name,c.value);
            ignored(owner,c,"qualified Directory metadata; reference handler no-op, not engine semantics");return true;
        }
        if(c.name=="BSComponentDB::CTName") {ignored(owner,c,"name metadata is not a shader writer");return true;}
        return false;
    }
    void context() {
        const auto& c=request.context;
        need(c.static_lighting_property,"caller must qualify static NIF BSLighting/no controller/no alpha property");
        need(c.vertex_count>0&&(c.uv1_count==0||c.uv1_count==c.vertex_count)&&(c.uv2_count==0||c.uv2_count==c.vertex_count)&&(c.color_count==0||c.color_count==c.vertex_count),"incoherent mesh attribute counts");
    }
    Json state_evidence(uint32_t id,const State& state) {
        Json::Array components;
        for(size_t i=0;i<state.components.size();++i) {const auto& c=state.components[i];Json::Array ordinals;for(auto n:c.ordinals)ordinals.emplace_back(n);
            retain(c.value);const char* disposition=c.payload_skipped?"unconsumed; NOT constructor/default":"typed-consumed";
            if(c.value&&c.value->kind=="reference-unapplied-controller-default")disposition="reference-unapplied-controller-default; NOT wire/typed-consumed";
            else if(c.value&&c.value->kind=="opaque-directory")disposition="qualified-directory-opaque";
            components.push_back(Json::Object{{"class_name",c.name},{"slot",c.slot},{"source_order",i},{"event_ordinals",std::move(ordinals)},
                {"payload_state",disposition},{"raw",value_json(db,c.value)}});
        }
        return Json::Object{{"db_id",id},{"terminal_type",db.type(id)},{"components",std::move(components)}};
    }
    Json audit() {
        Json::Array objects,controller_events,resets,directory;
        for(const auto& [id,state]:evaluated.states)objects.push_back(state_evidence(id,state));
        for(const auto& event:evaluated.events)if(event.event.name==controller) {
            retain(event.value);
            if(db.chunks.at(event.event.ordinal).tag=="DIFF")controller_events.push_back(empty_controller_diff_event_json_v2(db,event));
            else controller_events.push_back(empty_controller_event_json(db,event));
        }
        for(const auto& reset:evaluated.controller_resets) {retain(reset.source_value);retain(reset.default_value);resets.push_back(controller_reset_json(db,reset));}
        for(const auto& event:evaluated.directory_events) {retain(event.value);directory.push_back(directory_event_json(db,event));}
        return Json::Object{{"authority","reference-not-game"},{"reference_source",reference},{"scope","static opaque ordered two-layer PositionContrast reference; not a generic graph"},
            {"source_sha256",db.input.source.sha256},{"cdb_bytes",db.input.source.size},{"target_db_id",root},{"source_objects",std::move(objects)},
            {"decisions",decisions},{"typed_links",links},{"unconsumed_components",unconsumed},
            {"controller_profile","empty-controller-static-v2"},{"controller_events",std::move(controller_events)},{"controller_copy_resets",std::move(resets)},
            {"directory_metadata",std::move(directory)},{"retained_evidence_units",evidence_units},{"binding_verified",false},{"resource_obligation","every nonempty effective binding must load; no zero-weight/off-channel/failure fallback"}};
    }
};
struct RootSelection {std::array<uint32_t,6> layers{};std::array<uint32_t,5> blenders{};std::string shader="BaseMaterial";};
RootSelection classify(Projection& p,const State& state) {
    RootSelection out;
    for(const auto& c:state.components) {
        if(c.name=="BSMaterial::LayerID"&&c.slot<out.layers.size())out.layers[c.slot]=p.link(child(c.value,0),out.layers[c.slot],"Layer",p.root,"root.layer");
        else if(c.name=="BSMaterial::BlenderID"&&c.slot<out.blenders.size())out.blenders[c.slot]=p.link(child(c.value,0),out.blenders[c.slot],"Blender",p.root,"root.blender");
        else if(c.name=="BSMaterial::ShaderModelComponent")out.shader=p.text(child(c.value,0),out.shader,"root.shader_model");
    }
    return out;
}
unsigned mask(const RootSelection& root) {unsigned bits=0;for(size_t i=0;i<root.layers.size();++i)if(root.layers[i])bits|=1U<<i;return bits;}
PbrUvProjection uv(Projection& p,uint32_t id,std::string_view purpose) {
    PbrUvProjection out;const size_t begin=p.decisions.size();
    p.fact("uv.scale",Json::Array{1,1},{},"material.cpp:128-133 defaultUVStream constructor");
    p.fact("uv.offset",Json::Array{0,0},{},"material.cpp:128-133 defaultUVStream constructor");
    p.fact("uv.channel",1,{},"material.cpp:132 One; renderer uses channel>1 for second UV");
    p.fact("uv.address",0,{},"material.cpp:131 Wrap");
    unsigned channel=1,address=0;
    if(id)for(const auto& c:p.object(id,"UVStream").components) {
        if(p.metadata(id,c))continue;
        if(c.name=="BSMaterial::Scale"||c.name=="BSMaterial::Offset") {
            const auto v=child(c.value,0);p.need(!v||(v->kind=="class"&&v->name=="XMFLOAT2"&&v->children.size()==2),"UV vector must be XMFLOAT2",id,purpose,v);
            auto& value=c.name=="BSMaterial::Scale"?out.scale:out.offset;
            value.x=p.number(child(v,0),value.x,"uv.x");value.y=p.number(child(v,1),value.y,"uv.y");
        } else if(c.name=="BSMaterial::Channel")channel=p.enumeration(child(c.value,0),channel,{"Zero","One","Two","Three"},"uv.channel");
        else if(c.name=="BSMaterial::TextureAddressModeComponent")address=p.enumeration(child(c.value,0),address,{"Wrap","Clamp","Mirror","Border"},"uv.address");
        else p.fail("unclassified active UV component",id,c.name,c.value);
    }
    p.need(address<=1,"Mirror/Border UV is unsupported",id,purpose);
    out.source_channel=channel;out.coordinates=channel>1?PbrUvSet::second:PbrUvSet::first;out.address=address?PbrAddressMode::clamp:PbrAddressMode::wrap;
    const auto count=channel>1?p.request.context.uv2_count:p.request.context.uv1_count;
    p.need(count==p.request.context.vertex_count&&count>0,"required first/second UV stream is missing/incomplete",id,purpose);
    Json::Array decisions(p.decisions.begin()+std::ptrdiff_t(begin),p.decisions.end());
    out.evidence=Json::Object{{"purpose",purpose},{"uv_stream_db_id",id},{"source_channel",channel},{"coordinate_set",uint32_t(out.coordinates)},
        {"authority",id?"typed UV object plus explicit reference constructor/no-write predictions":"reference-default-UVStream; NOT observed"},{"decisions",std::move(decisions)}};return out;
}
// Fixed380631 glproperty.cpp:898-905 normalizes with one f32 reciprocal
// then multiplication (FloatVector4::operator*=), not per-lane division.
constexpr float packed_byte_reciprocal=1.0f/255.0f;
float linear_color(float value) {
    // Frozen normalized DDSTexture16::srgbExpand polynomial, not IEC and not
    // RGBA8 tint packing. Same binary32 ordering as accepted object color.
    volatile float squared=value*value;volatile float fourth=squared*-0.13984761f;
    volatile float third=value*0.58740202f;volatile float quadratic=third+0.50849240f;
    volatile float combined=fourth+quadratic;volatile float polynomial=combined*squared;
    volatile float linear=value*0.04395319f;return polynomial+linear;
}
struct TextureState {
    std::string path;uint32_t packed=0xffffffffU;bool enabled=false;
    Node path_raw,enabled_raw,color_raw;
};
void color_vector(Projection& p,const Node& color,std::array<float,4>& values,std::string_view label) {
    p.need(!color||(color->name=="BSMaterial::Color"&&color->kind=="class"),"stored color must be typed BSMaterial::Color",0,label,color);
    const auto v=child(color,0);p.need(!v||(v->name=="XMFLOAT4"&&v->kind=="class"&&v->children.size()==4),"Color.Value must be XMFLOAT4",0,label,v);
    for(size_t i=0;i<4;++i)values[i]=p.number(child(v,i),values[i],label,true);
}
void replacement(Projection& p,TextureState& t,const Node& n) {
    p.need(!n||(n->name=="BSMaterial::TextureReplacement"&&n->kind=="class"),"mask replacement has wrong schema",0,"replacement",n);
    if(!n)return;
    const auto enabled=child(n,0),color=child(n,1);
    t.enabled=p.boolean(enabled,t.enabled,"replacement.enabled");if(enabled)t.enabled_raw=enabled;
    std::array<float,4> rgba;for(size_t i=0;i<4;++i)rgba[i]=float((t.packed>>(8*i))&255)*packed_byte_reciprocal;
    if(color) {color_vector(p,color,rgba,"replacement.stored_color");t.packed=packed_color(rgba);t.color_raw=color;}
}
void path_write(Projection& p,TextureState& t,const Node& n,bool replace) {
    if(!replace&&!t.path.empty())return; // TextureFile does not overwrite/read a prior path
    if(!n) {p.fact("texture.path",t.path,{},"raw-null/no handler write, distinct from explicit empty");return;}
    const auto raw=p.text(n,"","texture.path");t.path=texture_path(raw);if(!t.path.empty())t.path=normalize_logical_path(t.path);t.path_raw=n;
}
void source_texture(Projection& p,TextureState& t,const Node& n) {
    p.need(!n||(n->name=="BSMaterial::SourceTextureWithReplacement"&&n->kind=="class"),"mask source has wrong typed schema",0,"mask",n);
    if(!n)return;
    const auto texture=child(n,0);p.need(!texture||texture->name=="BSMaterial::MRTextureFile","mask source texture must be MRTextureFile",0,"mask",texture);
    path_write(p,t,child(texture,0),true);replacement(p,t,child(n,1));
}
Json texture_evidence(Projection& p,const TextureState& t) {
    return Json::Object{{"effective_path",t.path},{"raw_path",value_json(p.db,t.path_raw)},{"effective_enabled",t.enabled},
        {"raw_enabled",value_json(p.db,t.enabled_raw)},{"raw_stored_color",value_json(p.db,t.color_raw)},{"effective_packed_rgba8",t.packed},
        {"constructor_path",""},{"constructor_enabled",false},{"enabled_source",t.enabled_raw?"typed Bool source; false is a write":"constructor-reference-not-observed; null Enabled did not write"},
        {"path_source",t.path_raw?"typed String source; empty is a write":"constructor-reference-not-observed; raw-null did not write"},
        {"color_source",t.color_raw?"typed Color container; absent channel writes retain constructor/prior channels":"reference constructor; NOT observed"},
        {"binding_verified",false},{"failure_fallback",false},{"reference_source","material.cpp constructors; matcomps.cpp:1116-1178,1447-1470,2240-2274"}};
}
ScalarMaskProjection scalar_mask(Projection& p,const TextureState& state,uint32_t uv_id,ScalarMaskPurpose purpose) {
    ScalarMaskProjection out;out.purpose=purpose;out.logical_path=state.path;
    out.kind=!state.path.empty()?ScalarMaskKind::texture:state.enabled?ScalarMaskKind::authored_constant:ScalarMaskKind::reference_one;
    out.linear_r=state.enabled?float(state.packed&255)*packed_byte_reciprocal:1.0f;
    out.uv=uv(p,uv_id,purpose==ScalarMaskPurpose::blender?"blender-mask":"global-detail-mask");
    out.evidence=texture_evidence(p,state);out.evidence["purpose"]=uint32_t(purpose);out.evidence["kind"]=uint32_t(out.kind);
    out.evidence["reference_one_source"]="stf_default.frag:299-318: missing mask factor is one, not a DDS/failure fallback";
    out.evidence["stored_color_is_enable_authority"]=false;return out;
}
struct RootState {
    bool two_sided=false,detail_flag=false,detail_settings_enabled=false;
    TextureState detail;uint32_t detail_uv=0;
};
RootState root_flags(Projection& p,const State& state) {
    RootState out;bool opacity=false,dither=false,emissive=false,layered_emissive=false,translucency=false,vegetation=false,decal=false,parallax=false;
    unsigned route=0;float threshold=1.0f/3.0f;
    p.fact("root.flags",0,{},"material.cpp:27-61 flags0, Deferred, no detail settings; NOT observed false gates");
    p.fact("root.detail_flag",false,{},"material.cpp:29,57 Flag_UseDetailBlender absent in constructor");
    for(const auto& c:state.components) {
        if(p.metadata(p.root,c))continue;
        if(named(c.name,{"BSMaterial::LayerID","BSMaterial::BlenderID"}))continue;
        if(c.name=="BSMaterial::ShaderModelComponent") {if(child(c.value,0))out.two_sided=false;}
        else if(c.name=="BSMaterial::ParamBool") {if(c.slot==0)out.two_sided=p.boolean(child(c.value,0),out.two_sided,"root.two_sided");else p.ignored(p.root,c,"root ParamBool only writes slot0");}
        else if(c.name=="BSMaterial::ShaderRouteComponent")route=p.enumeration(child(c.value,0),route,{"Deferred","Effect","PlanetaryRing","PrecomputedScattering","Water"},"root.route");
        else if(c.name=="BSMaterial::AlphaSettingsComponent") {
            opacity=p.boolean(child(c.value,0),opacity,"root.has_opacity");threshold=p.number(child(c.value,1),threshold,"root.alpha_threshold",true);dither=p.boolean(child(c.value,4),dither,"root.dither");
        } else if(c.name=="BSMaterial::LayeredEmissivityComponent")layered_emissive=p.boolean(child(c.value,0),layered_emissive,"root.layered_emissive");
        else if(c.name=="BSMaterial::EmissiveSettingsComponent")emissive=p.boolean(child(c.value,0),emissive,"root.emissive");
        else if(c.name=="BSMaterial::TranslucencySettingsComponent")translucency=p.boolean(child(c.value,0),translucency,"root.translucency");
        else if(c.name=="BSMaterial::VegetationSettingsComponent")vegetation=p.boolean(child(c.value,0),vegetation,"root.vegetation");
        else if(c.name=="BSMaterial::DecalSettingsComponent") {
            decal=p.boolean(child(c.value,0),decal,"root.decal");const auto projected=child(c.value,5);
            p.need(!projected||projected->name=="BSMaterial::ProjectedDecalSettings","projected decal schema mismatch",p.root,c.name,projected);
            parallax=p.boolean(child(projected,0),parallax,"root.projected_parallax");
        } else if(c.name=="BSMaterial::DetailBlenderSettingsComponent") {
            // This handler fresh-constructs its settings for each component. The
            // root flag is only overwritten when readBool succeeds. Keep both.
            out.detail=TextureState{};out.detail_uv=0;out.detail_settings_enabled=false;
            p.fact("detail.settings_enabled",false,{},"matcomps.cpp:112-119,1810-1820 fresh detail constructor per handler");
            const auto inner=child(c.value,0);p.need(!inner||inner->name=="BSMaterial::DetailBlenderSettings","detail settings schema mismatch",p.root,c.name,inner);
            const auto enabled=child(inner,0);out.detail_settings_enabled=p.boolean(enabled,false,"detail.settings_enabled");
            if(enabled)out.detail_flag=p.boolean(enabled,out.detail_flag,"root.detail_flag");
            source_texture(p,out.detail,child(inner,1));out.detail_uv=p.link(child(child(inner,2),0),0,"UVStream",p.root,"detail.uv");
        } else if(named(c.name,{"BSMaterial::LODMaterialID","BSMaterial::LevelOfDetailSettings","BSMaterial::CollisionComponent"}))p.ignored(p.root,c,"selected current material reference: LOD/physics metadata is not evaluated");
        else p.fail("unclassified/unsupported active root component",p.root,c.name,c.value);
    }
    // Owner ruling 2026-12-10: decal- and opacity-flagged two-layer materials project as an
    // opaque surface too; the consumer decides alpha from the DDS alpha channel.
    p.need(route==0&&!dither&&!emissive&&!layered_emissive&&!translucency&&!vegetation&&!parallax,"two-layer reference requires static Deferred, no emission/SSS/animation/parallax",p.root);
    p.fact("root.decal_admitted_as_opaque",decal,{},"owner ruling: decal materials project as opaque base color; no decal blending claim");
    p.fact("root.opacity_admitted_as_opaque",opacity,{},"owner ruling: opacity-flagged materials keep their bindings; consumer decides alpha");
    return out;
}
struct LayerLinks {uint32_t material=0,uv=0;};
LayerLinks layer_links(Projection& p,uint32_t id) {
    LayerLinks out;
    for(const auto& c:p.object(id,"Layer").components) {
        if(p.metadata(id,c))continue;
        if(c.name=="BSMaterial::MaterialID")out.material=p.link(child(c.value,0),out.material,"Material",id,"layer.material");
        else if(c.name=="BSMaterial::UVStreamID")out.uv=p.link(child(c.value,0),out.uv,"UVStream",id,"layer.uv");
        else p.fail("unclassified active Layer component",id,c.name,c.value);
    }
    p.need(out.material!=0,"Layer has no Material; no default-material fallback",id,"layer.material");return out;
}
PbrLayerProjection layer(Projection& p,uint32_t id,const PbrLayerProjection* color_fallback=nullptr) {
    const auto dependencies=layer_links(p,id);const auto material=p.object(dependencies.material,"Material");
    uint32_t set_id=0;unsigned mode=1;bool vertex_tint=false,flipbook=false;std::array<float,4> tint{1,1,1,0};
    p.fact("material.tint",Json::Array{1,1,1,0},{},"material.cpp:102-110 floating tint, Lerp, no vertex tint, no flipbook");
    p.fact("material.vertex_tint",false,{},"material.cpp:105 colorModeFlags1 has no bit1; NOT source-observed");
    for(const auto& c:material.components) {
        if(p.metadata(dependencies.material,c))continue;
        if(c.name=="BSMaterial::TextureSetID")set_id=p.link(child(c.value,0),set_id,"TextureSet",dependencies.material,"material.texture_set");
        else if(c.name=="BSMaterial::Color")color_vector(p,c.value,tint,"material.tint");
        else if(c.name=="BSMaterial::MaterialOverrideColorTypeComponent")mode=p.enumeration(child(c.value,0),mode,{"Multiply","Lerp"},"material.tint_mode");
        else if(c.name=="BSMaterial::ParamBool") {if(c.slot==0)vertex_tint=p.boolean(child(c.value,0),vertex_tint,"material.vertex_tint");else p.ignored(dependencies.material,c,"Material ParamBool handler ignores nonzero slots");}
        else if(c.name=="BSMaterial::FlipbookComponent")flipbook=p.boolean(child(c.value,0),flipbook,"material.flipbook");
        else if(named(c.name,{"BSMaterial::MaterialID","BSMaterial::UVStreamID"}))p.ignored(dependencies.material,c,"wrong-owner handler no-op on Material/type4; does NOT disconnect parent Layer links");
        else p.fail("unclassified active Material component",dependencies.material,c.name,c.value);
    }
    p.need(set_id!=0,"Material has no TextureSet; no default-texture-set fallback",dependencies.material,"material.texture_set");
    p.need(!vertex_tint&&!flipbook,"Material vertex tint/flipbook is not implemented",dependencies.material);
    PbrLayerProjection out;out.uv=uv(p,dependencies.uv,"layer");
    const bool identity=mode?tint[3]==0:(tint[0]==1&&tint[1]==1&&tint[2]==1);
    std::array<float,4> converted;for(size_t i=0;i<4;++i)converted[i]=i==3?tint[i]:linear_color(tint[i]);
    if(!identity) {out.color_transform.operation=mode?LitColorOperation::lerp:LitColorOperation::multiply;out.color_transform.linear_tint=converted;}
    out.color_transform.evidence=Json::Object{{"encoded_float_tint",Json::Array{tint[0],tint[1],tint[2],tint[3]}},{"linear_float_tint",Json::Array{converted[0],converted[1],converted[2],converted[3]}},
        {"raw_mode",mode},{"identity_canonical",identity},{"rgba8_quantized",false},{"alpha_role","Lerp weight, not opacity"},{"conversion","normalized DDSTexture16::srgbExpand polynomial; no tint packing"}};
    constexpr std::array<uint32_t,21> defaults{0xff000000U,0xffff8080U,0xffffffffU,0xff000000U,0xff000000U,0xffffffffU,0xff000000U,0xff000000U,0xff000000U,0xff808080U,0xff000000U,0xff808080U,0xff000000U,0xff000000U,0xff808080U,0xff808080U,0xff808080U,0xff000000U,0xff000000U,0xffffffffU,0xff808080U};
    std::array<TextureState,21> textures;for(size_t i=0;i<textures.size();++i)textures[i].packed=defaults[i];
    float strength=1;Node strength_raw;
    p.fact("texture_set.normal_strength",1,{},"material.cpp:114-125 floatParam constructor1; NOT observed");
    for(const auto& c:p.object(set_id,"TextureSet").components) {
        if(p.metadata(set_id,c))continue;
        if(c.name=="BSMaterial::MaterialParamFloat") {const auto n=child(c.value,0);strength=p.number(n,strength,"texture_set.normal_strength",true);if(n)strength_raw=n;}
        else if(named(c.name,{"BSMaterial::TextureFile","BSMaterial::MRTextureFile","BSMaterial::TextureReplacement"})) {
            if(c.slot>=textures.size()) {p.ignored(set_id,c,"reference TextureSet handler ignores slot>=21");continue;}
            auto& state=textures[c.slot];
            if(c.name=="BSMaterial::TextureReplacement")replacement(p,state,c.value);
            else path_write(p,state,child(c.value,0),c.name=="BSMaterial::MRTextureFile");
        } else if(named(c.name,{"BSMaterial::MipBiasSetting","BSMaterial::TextureResolutionSetting","BSMaterial::TextureSetKindComponent","BSMaterial::ParamBool"}))p.ignored(set_id,c,"reference mip/resolution metadata or owner-specific no-op, not a new channel writer");
        else p.fail("unclassified active TextureSet component",set_id,c.name,c.value);
    }
    constexpr std::array<unsigned,5> slots{0,1,3,4,5};
    Json curvature;
    // Extra channels of the same TextureSet are recorded and ignored rather than rejecting the
    // whole layer; the projection samples only the five roles below and claims nothing else.
    Json::Array ignored_channels;
    for(size_t slot=0;slot<textures.size();++slot)if(std::find(slots.begin(),slots.end(),slot)==slots.end()) {
        const auto& state=textures[slot];
        if(slot==9&&state.path.empty()&&!state.enabled) {
            curvature=texture_evidence(p,state);curvature["disposition"]="reference-viewer-unconsumed-curvature";
            curvature["reason"]="renderer.cpp:484-536 samples j<9; no AO/fuzz/game interpretation";
            continue;
        }
        ignored_channels.push_back(Json::Object{{"texture_set_slot",slot},
            {"effective_path",state.path},{"replacement_enabled",state.enabled},{"sampled",false},
            {"authority","reference-not-game"},
            {"disposition","unconsumed extra channel; recorded, never sampled or defaulted"}});
    }
    bool color_fallback_used=false;
    for(size_t role=0;role<slots.size();++role) {
        const auto slot=slots[role];const auto& state=textures[slot];auto& binding=out.bindings[role];
        const bool color_absent=state.path.empty()&&!state.enabled;
        p.need(role!=0||!color_absent||color_fallback!=nullptr,
            "layer color requires actual file, enabled authored constant, or a bound fallback layer",set_id,"color");
        binding.kind=!state.path.empty()?LitBindingKind::texture:state.enabled?LitBindingKind::authored_constant:LitBindingKind::reference_default;
        binding.logical_path=state.path;std::array<float,4> rgba;for(size_t i=0;i<4;++i)rgba[i]=float((state.packed>>(8*i))&255)*packed_byte_reciprocal;
        if(role==0) {binding.constant=rgba;for(size_t i=0;i<3;++i)binding.constant[i]=linear_color(rgba[i]);}
        else if(role==1) {if(binding.kind==LitBindingKind::reference_default)binding.constant={0,0,1,1};else {const float x=rgba[0]*2-1,y=rgba[1]*2-1;binding.constant={x,y,std::sqrt(std::max(1-x*x-y*y,0.0f)),1};}}
        else binding.constant={binding.kind==LitBindingKind::reference_default?(role==4?1.0f:0.0f):rgba[0],0,0,1};
        binding.evidence=texture_evidence(p,state);binding.evidence["role"]=role;binding.evidence["texture_set_slot"]=slot;
        binding.evidence["kind"]=uint32_t(binding.kind);binding.evidence["constant_used"]=binding.kind!=LitBindingKind::texture;
        binding.evidence["conversion"]=role==0?"replacement nearest-even RGBA8 then viewer RGB polynomial; DDS is sRGB SRV":role==1?"replacement UNORM XY to signed; BC5_SNORM files already signed; strength/blend/order evaluated only by renderer":"linear R; reference rough/metal0 and AO1";
        if(role==0&&color_absent&&color_fallback) {
            // An upper layer whose TextureSet carries neither a color file nor an enabled
            // authored constant borrows the base layer color instead of rejecting the whole
            // material. No reference default is invented, and the borrow is recorded here.
            binding=color_fallback->bindings[0];
            binding.evidence["role"]=role;
            binding.evidence["color_fallback"]=Json::Object{
                {"policy","upper-layer color borrows the base layer color"},
                {"reason","layer TextureSet has no color file and no enabled authored constant"},
                {"reference_default_invented",false},{"source_layer_ordinal",0}};
            binding.evidence["conversion"]="inherited from the base layer color binding; no packing of its own";
            color_fallback_used=true;
        }
    }
    out.normal_strength=strength;
    out.evidence=Json::Object{{"layer_db_id",id},{"material_db_id",dependencies.material},{"texture_set_db_id",set_id},{"uv_stream_db_id",dependencies.uv},
        {"normal_strength_raw",value_json(p.db,strength_raw)},{"normal_strength",strength},{"unconsumed_curvature",std::move(curvature)},
        {"ignored_unconsumed_channels",std::move(ignored_channels)},{"color_fallback_used",color_fallback_used},
        {"authority","reference-not-game"},{"binding_verified",false},{"normal_order","per-layer strength and reconstruction, then mixing in renderer; no early normalization here"}};
    out.evidence["layer_source"]=p.state_evidence(id,p.object(id,"Layer"));
    out.evidence["material_source"]=p.state_evidence(dependencies.material,material);
    out.evidence["texture_set_source"]=p.state_evidence(set_id,p.object(set_id,"TextureSet"));
    return out;
}
struct BlenderState {PositionContrastProjection projection;TextureState mask;uint32_t uv_id=0;};
BlenderState blender(Projection& p,uint32_t id) {
    BlenderState out;unsigned mode=0,channel=0;std::array<bool,8> flags{true,true,true,true,true,false,true,false};
    std::array<float,5> parameters{0.5f,0.5f,0.5f,1,1};const auto begin=p.decisions.size();
    p.fact("blender.bool_params",Json::Array{true,true,true,true,true,false,true,false},{},"material.cpp:71-93 Blender constructor; NOT observed source bools");
    p.fact("blender.float_params",Json::Array{0.5,0.5,0.5,1,1},{},"material.cpp:80-84; contrast_uniform is stored slot3, no 1-x conversion");
    p.fact("blender.color_channel",0,{},"material.cpp:78 Red constructor; NOT observed");
    for(const auto& c:p.object(id,"Blender").components) {
        if(p.metadata(id,c))continue;
        if(c.name=="BSMaterial::BlendModeComponent")mode=p.enumeration(child(c.value,0),mode,{"Linear","Additive","PositionContrast","None","CharacterCombine","Skin"},"blender.mode");
        else if(c.name=="BSMaterial::ParamBool") {if(c.slot<flags.size())flags[c.slot]=p.boolean(child(c.value,0),flags[c.slot],"blender.bool_param");else p.ignored(id,c,"Blender bool handler ignores slot>=8");}
        else if(c.name=="BSMaterial::MaterialParamFloat") {if(c.slot<parameters.size())parameters[c.slot]=p.number(child(c.value,0),parameters[c.slot],"blender.float_param",true);else p.ignored(id,c,"Blender float handler ignores out-of-range slot");}
        else if(c.name=="BSMaterial::BlendParamFloat")p.ignored(id,c,"matcomps.cpp:1364-1368 readBlendParamFloat is a no-op; not a uniform writer");
        else if(c.name=="BSMaterial::ColorChannelTypeComponent")channel=p.enumeration(child(c.value,0),channel,{"Red","Green","Blue","Alpha"},"blender.color_channel");
        else if(c.name=="BSMaterial::UVStreamID")out.uv_id=p.link(child(c.value,0),out.uv_id,"UVStream",id,"blender.uv");
        else if(c.name=="BSMaterial::TextureReplacement")replacement(p,out.mask,c.value);
        else if(named(c.name,{"BSMaterial::TextureFile","BSMaterial::MRTextureFile"}))path_write(p,out.mask,child(c.value,0),c.name=="BSMaterial::MRTextureFile");
        else p.fail("unclassified active Blender component",id,c.name,c.value);
    }
    p.need(mode==2,"two-layer reference supports only PositionContrast",id,"blend_mode");
    auto& b=out.projection;b.position=parameters[2];b.effective_contrast_uniform=parameters[3];b.mask_intensity=parameters[4];
    b.vertex_channel=MaskColorChannel(channel);b.use_vertex_mask=flags[5];b.use_detail_mask=flags[7];
    b.channels={flags[0],flags[1],flags[2],flags[3],flags[6]};b.normal_mode=flags[4]?TwoLayerNormalMode::additive_xy:TwoLayerNormalMode::normalized_lerp;
    Json::Array decisions(p.decisions.begin()+std::ptrdiff_t(begin),p.decisions.end());
    b.evidence=Json::Object{{"blender_db_id",id},{"decisions",std::move(decisions)},
        {"uniform_conversion","effective_contrast_uniform = finite clamped MaterialParamFloat slot3 or constructor1; never 1-x"},
        {"reference_source","material.cpp:71-93 -> matcomps.cpp:1836-1848 -> renderer.cpp:565 -> stf_default.frag:461-468"},{"authority","reference-not-game"}};
    return out;
}
} // namespace

static Selection select_impl(Database& db,const StarfieldLitMaterialRequest& request,bool export_preview) {
    Projection p(db,request);const auto root=p.object(p.root,"LayeredMaterial",true);const auto state=classify(p,root);
    if(mask(state)==1)return {Route::legacy_single,p.root,{},0};
    if(export_preview&&mask(state)==7&&state.shader=="3LayerStandard") {
        p.need(state.blenders[0]&&state.blenders[1]&&std::all_of(state.blenders.begin()+2,state.blenders.end(),[](auto id){return id==0;}),
            "three-layer preview requires exactly two ordered Blender links",p.root);
        return {Route::opaque_two_layer,p.root,{state.layers[0],state.layers[1]},state.blenders[0],state.layers[2],state.blenders[1]};
    }
    p.need(mask(state)==3&&state.shader=="2LayerStandard","new surface route requires exact 2LayerStandard/mask3",p.root);
    p.need(state.blenders[0]!=0&&std::all_of(state.blenders.begin()+1,state.blenders.end(),[](uint32_t id){return id==0;}),"new surface requires one ordered Blender",p.root);
    return {Route::opaque_two_layer,p.root,{state.layers[0],state.layers[1]},state.blenders[0]};
}
Selection select(Database& db,const StarfieldLitMaterialRequest& request) {
    return select_impl(db,request,false);
}
OpaqueTwoLayerProjection project_two_layer(Database& db,const StarfieldLitMaterialRequest& request,const Selection& selection) {
    Projection p(db,request);p.context();const auto root=p.object(p.root,"LayeredMaterial");const auto selected=classify(p,root);
    const bool three=selection.layer2!=0;
    p.need(selection.route==Route::opaque_two_layer&&selection.root==p.root&&mask(selected)==(three?7u:3u)&&
        selected.shader==(three?"3LayerStandard":"2LayerStandard")&&selection.layer2==selected.layers[2]&&
        selection.layers==std::array<uint32_t,2>{selected.layers[0],selected.layers[1]}&&selection.blender==selected.blenders[0]&&selection.blender&&
        selection.blender1==selected.blenders[1]&&bool(selection.blender1)==three,
        "stale/incorrect typed layered selection",p.root);
    p.need(std::all_of(selected.blenders.begin()+(three?2:1),selected.blenders.end(),[](uint32_t id){return id==0;}),"extra active Blender is unsupported",p.root);
    const auto flags=root_flags(p,root);OpaqueTwoLayerProjection out;
    for(size_t i=0;i<out.layers.size();++i) {
        try {out.layers[i]=layer(p,selection.layers[i],i==1?&out.layers[0]:nullptr);out.layers[i].evidence["layer_ordinal"]=i;}
        catch(const Error& error) {throw Error(error.code(),error.what(),Json::Object{{"layer_ordinal",i},{"layer_db_id",selection.layers[i]},
            {"logical_material",request.logical_material},{"cause_code",error.code()},{"cause",error.context()}});}
    }
    const auto blend=blender(p,selection.blender);out.blender=blend.projection;
    p.need(!out.blender.use_vertex_mask||request.context.color_count==request.context.vertex_count,
        "two-layer vertex mask needs a complete authored RGBA stream",p.root);
    out.blender_mask=scalar_mask(p,blend.mask,blend.uv_id,ScalarMaskPurpose::blender);
    if(three) {
        auto& step=out.third_layer.emplace();
        step.layer=layer(p,selection.layer2,&out.layers[0]);step.layer.evidence["layer_ordinal"]=2;
        const auto next=blender(p,selection.blender1);
        step.blender=next.projection;
        p.need(!step.blender.use_vertex_mask||request.context.color_count==request.context.vertex_count,
            "third-layer vertex mask needs a complete authored RGBA stream",p.root);
        step.mask=scalar_mask(p,next.mask,next.uv_id,ScalarMaskPurpose::blender);
    }
    out.detail_mask=scalar_mask(p,flags.detail,flags.detail_uv,ScalarMaskPurpose::global_detail);
    out.detail_enabled=flags.detail_flag&&flags.detail_settings_enabled;
    out.raster.source=db.input.source;out.raster.root_template="reference-opaque-two-layer-v1";out.raster.two_sided=flags.two_sided;
    // LocalMaterial UV remains canonical/unused; four projections are the sole
    // UV authorities. No Layer0 diffuse/texture is mirrored into this raster.
    out.evidence=p.audit();out.evidence["shader_model"]=selected.shader;out.evidence["layer_mask"]=mask(selected);
    out.evidence["detail_flag"]=flags.detail_flag;out.evidence["detail_settings_enabled"]=flags.detail_settings_enabled;
    out.evidence["detail_enabled"]=out.detail_enabled;out.evidence["normal_domain"]="finite constants/UV/parameters; texture-sampled degeneracy must reject in renderer before publish, never flat fallback";
    out.raster.metadata=out.evidence;return out;
}

// Export-only projection. Replay the authored object order but consume only
// the links and values needed by the flat material; never decode unknown USER
// payloads or claim their rendering semantics.
StarfieldLitMaterial project_export_fallback(Database& db,const StarfieldLitMaterialRequest& request,
    std::string_view reason,bool two_layer) {
    StarfieldLitMaterial out;
    out.base.source=db.input.source;
    out.base.root_template="reference-studio-ggx-v1";
    out.base.two_sided=true;
    out.bindings[0].kind=LitBindingKind::authored_constant;
    out.bindings[0].constant={0.24f,0.24f,0.25f,1};
    out.bindings[1].constant={0,0,1,1};out.bindings[4].constant={1,0,0,1};
    std::string color_source="neutral_default";
    const auto logical=normalize_logical_path(request.logical_material);
    const bool glass_directory=logical.starts_with("materials/common/glass/");
    const auto configure_glass=[&](float opacity) {
        out.base.alpha=opacity;out.base.alpha_blend=true;out.base.z_write=false;out.base.preview_alpha_blend=true;
        out.bindings[0].constant={.24f,.24f,.24f,1};out.bindings[2].constant={.15f,0,0,1};
        out.degradation_reason="glass_projected_approx";
    };
    const auto slash=logical.rfind('/');const auto stem=logical.substr(slash+1);
    for(const auto& [name,rgba]:std::initializer_list<std::pair<std::string_view,std::array<float,4>>>{
        {"black",{.03f,.03f,.03f,1}},{"white",{.74f,.74f,.73f,1}},{"grey",{.30f,.30f,.31f,1}},
        {"gray",{.30f,.30f,.31f,1}},{"red",{.34f,.03f,.03f,1}},{"blue",{.03f,.07f,.28f,1}},
        {"green",{.05f,.17f,.05f,1}},{"rust",{.28f,.10f,.04f,1}},{"metal",{.30f,.30f,.32f,1}}}) {
        if(stem.find(name)!=std::string::npos){out.bindings[0].constant=rgba;color_source="material_name_constant";break;}
    }
    std::string fallback_error;
    try {
        Projection p(db,request);
        auto get=[&](uint32_t id,std::initializer_list<std::string_view> names) {
            std::set<uint32_t> selected;db.add_bases(id,selected);
            auto typed=replay(db,selected,db.events(selected),[&](const Event& e){return named(e.name,names);},
                ReplayProfile::export_color_fallback);
            return typed.states.at(id);
        };
        auto field=[&](const Node& n,std::string_view name) -> Node {
            if(!n)return {};
            const auto& fields=db.classes.at(n->name).fields;
            for(size_t i=0;i<fields.size();++i)if(fields[i].name==name)return child(n,i);
            return {};
        };
        auto root_component=[&](std::string_view name) -> Node {
            for(const auto& c:get(p.root,{name}).components)if(c.name==name&&c.slot==0)return c.value;
            return {};
        };
        std::string shader;
        try {shader=p.text(child(root_component("BSMaterial::ShaderModelComponent"),0),{},"fallback.shader_model");}
        catch(const Error& e){if(e.code()=="resource_limit"||e.code()=="cdb_budget")throw;}
        // Translucent thin/two-sided materials also describe leaf cards. Their
        // presence alone must not replace authored albedo with grey glass.
        const bool glass_shader=named(shader,{"1LayerEffectGlass","1LayerEffectGlassNoFrost"});
        const bool generic_translucent=named(shader,{"TranslucentThin1Layer","TranslucentTwoSided1Layer"});
        // A supported emission projection is limited to the first authored
        // layer, with no secondary masks or adaptive exposure evaluation.
        try {
            auto component=root_component("BSMaterial::EmissiveSettingsComponent");
            bool layered=false;
            auto enabled=field(component,"Enabled");
            auto active=[](const Node& n){return n&&std::get_if<bool>(&n->scalar)&&std::get<bool>(n->scalar);};
            const bool single_enabled=active(enabled);
            if(!single_enabled) {component=root_component("BSMaterial::LayeredEmissivityComponent");layered=true;}
            if(active(field(component,"Enabled"))) {
                const auto settings=layered?component:field(component,"Settings");
                const auto slot=field(settings,layered?"FirstLayerIndex":"EmissiveSourceLayer");
                const auto light=field(settings,"LuminousEmittance");
                if((!slot||slot->c_string=="MATERIAL_LAYER_0")&&light&&light->ref==0xffffff11U&&light->nonfinite.empty()) {
                    const auto* value=std::get_if<double>(&light->scalar);
                    if(value&&std::isfinite(*value)&&*value>=0&&*value<=std::numeric_limits<float>::max()) {
                        std::array<float,4> rgba{1,1,1,1};
                        const auto tint=field(settings,layered?"FirstLayerTint":"EmissiveTint");
                        if(tint)color_vector(p,tint,rgba,"emissive.tint");
                        out.base.emissive=LocalEmission{{linear_color(rgba[0]),linear_color(rgba[1]),linear_color(rgba[2])},float(*value),{}};
                    }
                }
            }
        } catch(const Error& e) {if(e.code()=="resource_limit"||e.code()=="cdb_budget")throw;}
        Node effect;
        if(glass_shader||generic_translucent||glass_directory||(!shader.empty()&&shader.find("Effect")!=std::string::npos)) {
            try {effect=root_component("BSMaterial::EffectSettingsComponent");}
            catch(const Error& e){if(e.code()=="resource_limit"||e.code()=="cdb_budget")throw;}
        }
        const auto is_glass=field(effect,"IsGlass");
        const bool authored_glass=is_glass&&std::get_if<bool>(&is_glass->scalar)&&std::get<bool>(is_glass->scalar);
        if(glass_shader||authored_glass||glass_directory) {
            auto number=[&](std::string_view name)->std::optional<float> {
                const auto n=field(effect,name);if(!n||n->ref!=0xffffff11U||!n->nonfinite.empty())return {};
                const auto* v=std::get_if<double>(&n->scalar);
                if(!v||!std::isfinite(*v)||*v<0||*v>1)return {};
                return float(*v);
            };
            auto base_alpha=number("MaterialOverallAlpha");
            const auto falloff=field(effect,"UseFallOff");
            const auto face_on=falloff&&std::get_if<bool>(&falloff->scalar)&&std::get<bool>(falloff->scalar)
                ? number("FalloffStartOpacity"):std::optional<float>{};
            const auto opacity=face_on?base_alpha.value_or(1)*(*face_on):base_alpha.value_or(.35f);
            configure_glass(opacity);
            std::string source="neutral_gray";
            try {
                uint32_t layer=0,material=0,set=0;
                for(const auto& c:get(p.root,{"BSMaterial::LayerID"}).components)
                    if(c.name=="BSMaterial::LayerID"&&c.slot==0)layer=p.link(child(c.value,0),0,"Layer",p.root,"glass.layer0");
                if(layer)for(const auto& c:get(layer,{"BSMaterial::MaterialID"}).components)
                    if(c.name=="BSMaterial::MaterialID"&&c.slot==0)material=p.link(child(c.value,0),0,"Material",layer,"glass.material");
                if(material)for(const auto& c:get(material,{"BSMaterial::Color","BSMaterial::TextureSetID"}).components) {
                    if(c.slot!=0)continue;
                    if(c.name=="BSMaterial::TextureSetID")set=p.link(child(c.value,0),0,"TextureSet",material,"glass.texture_set");
                    if(c.name=="BSMaterial::Color"&&child(c.value,0)) {
                        std::array<float,4> raw{1,1,1,0};color_vector(p,c.value,raw,"glass.tint");
                        // Color's alpha is tint weight, not fragment opacity.
                        if(raw[3]>0) {
                            out.bindings[0].constant={linear_color(raw[0]),linear_color(raw[1]),linear_color(raw[2]),1};
                            source="authored_layer0_tint";
                        }
                    }
                }
                if(set&&source=="neutral_gray") {
                    TextureState color;
                    for(const auto& c:get(set,{"BSMaterial::TextureFile","BSMaterial::MRTextureFile"}).components)
                        if(c.slot==0&&named(c.name,{"BSMaterial::TextureFile","BSMaterial::MRTextureFile"}))
                            path_write(p,color,child(c.value,0),c.name=="BSMaterial::MRTextureFile");
                    // Do not borrow a structural page or promote a glass mask/normal to albedo.
                    const auto& path=color.path;
                    if(path.starts_with("textures/common/glass/")&&path.ends_with("_color.dds")) {
                        out.bindings[0].kind=LitBindingKind::texture;
                        out.bindings[0].logical_path=path;out.base.diffuse_logical=path;
                        source="authored_layer0_glass_color_texture";
                    }
                }
            } catch(const Error& e){if(e.code()=="resource_limit"||e.code()=="cdb_budget")throw;}
            out.degradation_reason="glass_projected_approx";
            out.evidence=Json::Object{{"projection",out.degradation_reason},{"logical_material",logical},{"shader_model",shader},
                {"authored_is_glass",authored_glass},{"opacity",opacity},
                {"material_overall_alpha",base_alpha?Json(*base_alpha):Json()},
                {"face_on_falloff_opacity",face_on?Json(*face_on):Json()},
                {"color_source",source},
                {"policy","single-layer source-over; no structural albedo, distortion, angle-dependent refraction or transmission simulation"}};
            out.bindings[0].evidence=out.evidence;
            return out;
        }
        const auto root=get(p.root,{"BSMaterial::LayerID"});
        std::map<unsigned,uint32_t> layer_ids;
        for(const auto& c:root.components)if(c.name=="BSMaterial::LayerID")
            layer_ids[c.slot]=p.link(child(c.value,0),0,"Layer",p.root,"fallback.layer");
        for(const auto& [slot,layer_id]:layer_ids) {
            if(!layer_id||(two_layer&&slot!=0))continue;
            uint32_t material=0,set_id=0;
            for(const auto& c:get(layer_id,{"BSMaterial::MaterialID"}).components)
                if(c.name=="BSMaterial::MaterialID")material=p.link(child(c.value,0),material,"Material",layer_id,"fallback.material");
            if(!material)continue;
            for(const auto& c:get(material,{"BSMaterial::TextureSetID","BSMaterial::Color"}).components) {
                if(c.name=="BSMaterial::TextureSetID")set_id=p.link(child(c.value,0),set_id,"TextureSet",material,"fallback.texture_set");
                else if(c.name=="BSMaterial::Color"&&child(c.value,0)) {
                    std::array<float,4> raw{1,1,1,1};color_vector(p,c.value,raw,"fallback.tint");
                    out.bindings[0].constant={linear_color(raw[0]),linear_color(raw[1]),linear_color(raw[2]),1};
                    if(raw[3]>0||raw[0]!=1||raw[1]!=1||raw[2]!=1)
                        out.bindings[0].preview_base_color=std::array{out.bindings[0].constant[0],out.bindings[0].constant[1],out.bindings[0].constant[2]};
                    color_source="material_tint";
                }
            }
            if(!set_id)continue;
            std::map<unsigned,TextureState> textures;
            for(const auto& c:get(set_id,{"BSMaterial::TextureFile","BSMaterial::MRTextureFile","BSMaterial::TextureReplacement"}).components) {
                auto& state=textures[c.slot];
                if(named(c.name,{"BSMaterial::TextureFile","BSMaterial::MRTextureFile"}))
                    path_write(p,state,child(c.value,0),c.name=="BSMaterial::MRTextureFile");
                else if(c.name=="BSMaterial::TextureReplacement")replacement(p,state,c.value);
            }
            if(textures[0].enabled) {
                const auto packed=textures[0].packed;
                for(unsigned i=0;i<3;++i)out.bindings[0].constant[i]=linear_color(float((packed>>(8*i))&255)*packed_byte_reciprocal);
                out.bindings[0].preview_base_color=std::array{out.bindings[0].constant[0],out.bindings[0].constant[1],out.bindings[0].constant[2]};
                color_source="texture_replacement";
            }
            auto color=textures[0].path;
            if(!two_layer&&!color.ends_with("_color.dds")) {
                color.clear();
                for(const auto& [_,state]:textures)if(state.path.ends_with("_color.dds")){color=state.path;break;}
            }
            if(!color.empty()) {
                out.base.diffuse_logical=color;out.bindings[0].logical_path=color;
                out.bindings[0].kind=LitBindingKind::texture;color_source="resolved_color_page";
                if(slot==0&&out.base.emissive)out.base.emissive->logical_texture=color;
            }
            if(two_layer) {
                for(const auto& [role,channel]:std::array<std::pair<unsigned,unsigned>,2>{{{1,1},{2,3}}}) {
                    const auto& texture=textures[channel];
                    if(!texture.path.empty())out.bindings[role]={LitBindingKind::texture,texture.path,{0,0,0,1},{}};
                    else if(texture.enabled) {
                        auto& b=out.bindings[role];b.kind=LitBindingKind::authored_constant;
                        if(role==1){const float x=float(texture.packed&255)*packed_byte_reciprocal*2-1;
                            const float y=float((texture.packed>>8)&255)*packed_byte_reciprocal*2-1;
                            b.constant={x,y,std::sqrt(std::max(1-x*x-y*y,0.0f)),1};}
                        else b.constant[0]=float(texture.packed&255)*packed_byte_reciprocal;
                    }
                }
                break;
            }
            if(!color.empty())break;
        }
    } catch(const Error& error) {
        if(error.code()=="resource_limit"||error.code()=="cdb_budget")throw;
        fallback_error=error.code(); // no assertion that undecoded bytes carried useful bindings
    }
    if(glass_directory) {
        configure_glass(.35f);
        out.evidence=Json::Object{{"projection",out.degradation_reason},{"logical_material",logical},
            {"opacity",out.base.alpha},{"color_source","neutral_gray"},{"fallback_error",fallback_error}};
        out.bindings[0].evidence=out.evidence;
        return out;
    }
    out.degradation_reason=reason;
    if(out.base.emissive&&out.base.diffuse_logical.empty()) {
        const auto& rgba=out.bindings[0].constant;
        auto& color=out.base.emissive->color;
        color={color.x*rgba[0],color.y*rgba[1],color.z*rgba[2]};
    }
    out.evidence=Json::Object{{"authority","export-preview-not-game"},{"logical_material",logical},
        {"material_semantics_degraded",std::string(reason)},{"projection",two_layer?"two_layer->layer0":"first_color_or_tint"},
        {"fallback_error",fallback_error},{"color_source",color_source}};
    return out;
}

} // namespace bgs::scene::sfmat::lit_surface

namespace bgs::scene {
namespace {
void admit_batch(std::span<const StarfieldLitMaterialRequest> requests) {
    if(requests.empty()||requests.size()>4096)throw Error("invalid_arguments","Object surface batch requires 1..4096 requests");
}
std::vector<StarfieldSurfaceProjection> project_surface_batch(sfmat::Database& db,std::span<const StarfieldLitMaterialRequest> requests,bool export_degrade=false) {
    std::vector<StarfieldSurfaceProjection> results;results.reserve(requests.size());
    for(size_t i=0;i<requests.size();++i) {
        const auto& request=requests[i];
        // Only the export reader can supply an observed absent shader Name.
        // No fabricated CDB identity, no texture IO, no reason to reject mesh.
        if(export_degrade&&request.logical_material.empty()) {
            StarfieldLitMaterial flat;
            flat.base.root_template="reference-studio-ggx-v1";
            flat.bindings[0].kind=LitBindingKind::authored_constant;
            flat.bindings[0].constant={.7f,.7f,.7f,1};
            flat.bindings[1].constant={0,0,1,1};flat.bindings[4].constant={1,0,0,1};
            flat.degradation_reason="missing_material_name_projected_neutral";
            flat.evidence=Json::Object{{"projection",flat.degradation_reason},{"authority","preview-neutral; no authored CDB binding"}};
            results.emplace_back(std::move(flat));continue;
        }
        bool selected_two=false;
        try {
            const auto selection=sfmat::lit_surface::select_impl(db,request,export_degrade);
            selected_two=selection.route==sfmat::lit_surface::Route::opaque_two_layer;
            if(selection.route==sfmat::lit_surface::Route::legacy_single)results.emplace_back(sfmat::lit_surface::project_legacy_object_request(db,request));
            else if(selected_two)results.emplace_back(sfmat::lit_surface::project_two_layer(db,request,selection));
            else throw Error("unsupported_starfield_two_layer_material","unknown typed surface route");
        } catch(const Error& error) {
            if(export_degrade&&error.code()!="resource_limit"&&error.code()!="cdb_budget"&&error.code()!="invalid_arguments") {
                results.emplace_back(sfmat::lit_surface::project_export_fallback(db,request,
                    selected_two?std::string_view("two_layer->layer0"):std::string_view(error.code()),
                    selected_two||error.code()=="unsupported_starfield_two_layer_material"));
            } else throw Error(error.code(),error.what(),Json::Object{{"request_ordinal",i},{"logical_material",request.logical_material},{"cause_code",error.code()},{"cause",error.context()}});
        }
    }
    return results; // no partial projections escape any later request failure
}
} // namespace
std::vector<StarfieldSurfaceProjection> project_starfield_object_surface_materials(const FileData& file,std::span<const StarfieldLitMaterialRequest> requests) {
    admit_batch(requests);
    sfmat::Database db(file);
    return project_surface_batch(db,requests);
}
std::vector<StarfieldSurfaceProjection> detail::project_starfield_object_surface_materials_cached(
    const FileData& file,std::span<const StarfieldLitMaterialRequest> requests,std::shared_ptr<sfmat::Database>& db) {
    admit_batch(requests);
    if(!db) {
        export_profile::Scope phase(export_profile::Phase::cdb);
        db=std::make_shared<sfmat::Database>(file);
        db->index_material_identities();
    }
    sfmat::check(&db->input==&file,"invalid_arguments","CDB cache is bound to a different source");
    return project_surface_batch(*db,requests,true);
}
StarfieldLitMaterial detail::project_starfield_layer0_for_export(const FileData& file,
    const StarfieldLitMaterialRequest& request,const std::shared_ptr<sfmat::Database>& db) {
    sfmat::check(db && &db->input==&file,"invalid_arguments","Layer0 fallback requires the request's immutable CDB");
    return sfmat::lit_surface::project_export_fallback(*db,request,"two_layer->layer0",true);
}
} // namespace bgs::scene
