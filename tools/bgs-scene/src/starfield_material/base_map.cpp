#include "internal.hpp"
#include "lit_surface_internal.hpp"
#include "bgs_scene/lit_asset.hpp"
#include <algorithm>
#include <bit>
#include <cmath>

namespace bgs::scene::sfmat {
namespace {
// Static source facts, not target IDs. NifSkope 380631a408c54f82bfbd70786c75e8bfa4945ecb,
// mat_dump.cpp:49-115. Unknown is never silently mapped to BaseMaterial.
constexpr std::string_view shader_names[]{
    "1LayerEffect","1LayerEffectEmissive","1LayerEffectEmissiveOnly","1LayerEffectEmissiveOnlyRemap","1LayerEffectEmissiveRemap","1LayerEffectGlass","1LayerEffectGlassNoFrost","1LayerEffectRemap","1LayerEyebrow","1LayerMouth","1LayerPlanetDecal","1LayerStandard","1LayerStandardDecal","1LayerStandardDecalEmissive","2LayerEffect","2LayerEffectEmissive","2LayerEffectEmissiveOnly","2LayerEffectEmissiveOnlyRemap","2LayerEffectEmissiveRemap","2LayerEffectRemap","2LayerPlanetDecal","2LayerStandard","2LayerStandardEmissive","3LayerEffect","3LayerEffectEmissive","3LayerEffectEmissiveOnly","3LayerPlanetDecal","3LayerStandard","3LayerStandardEmissive","4LayerPlanetDecal","4LayerStandard","BaseMaterial","BodySkin1Layer","BodySkin2Layer","Character2Layer","Character3Layer","Character4Layer","CloudCard","ColorEmissive","Debug","Experimental","Eye1Layer","EyeWetness1Layer","GlobalLayer","Hair1Layer","Invisible","Occlusion","PlanetaryRing","Skin5Layer","StarmapBodyEffect","Terrain1Layer","TerrainEmissive1Layer","TranslucentThin1Layer","TranslucentTwoSided1Layer","TwoSided1Layer","Unknown","VegetationEmissive1Layer","VegetationEmissive2Layer","VegetationStandard1Layer","VegetationStandard2Layer","VegetationTranslucent1Layer","VegetationTranslucent2Layer","Water","Water1Layer"};
Node at(const Node& n,size_t index) {return n&&index<n->children.size()?n->children[index]:Node{};}
bool named(std::string_view name,std::initializer_list<std::string_view> list) {return std::find(list.begin(),list.end(),name)!=list.end();}
bool relevant(std::string_view type,const Event& e) {
    if(e.name=="BSComponentDB::CTName"||e.name=="BSBind::ControllerComponent")return true;
    if(type=="LayeredMaterial")return true; // all root behavior must be classified
    if(type=="Layer")return named(e.name,{"BSMaterial::MaterialID","BSMaterial::UVStreamID"});
    if(type=="Blender")return e.name=="BSMaterial::BlendModeComponent"||(e.name=="BSMaterial::ParamBool"&&uint16_t(e.key)==0);
    if(type=="Material")return named(e.name,{"BSMaterial::TextureSetID","BSMaterial::Color","BSMaterial::MaterialOverrideColorTypeComponent","BSMaterial::ParamBool","BSMaterial::FlipbookComponent"});
    if(type=="UVStream")return named(e.name,{"BSMaterial::Scale","BSMaterial::Offset","BSMaterial::Channel","BSMaterial::TextureAddressModeComponent"});
    if(type=="TextureSet")return (uint16_t(e.key)==0||uint16_t(e.key)==6)&&named(e.name,{"BSMaterial::TextureFile","BSMaterial::MRTextureFile"});
    return false;
}
struct Consumer {
    const FileData& file; Database& db; uint32_t target; std::set<uint32_t> selected,mode_objects; Replay evaluated;
    bool lit_mode{},object_color_mode{};
    ReplayProfile replay_profile=ReplayProfile::strict;
    Json::Array decisions,guards,ignored,links;
    Consumer(const FileData& f,Database& database,std::string_view logical,bool lit=false,bool object_color=false,ReplayProfile profile=ReplayProfile::strict):file(f),db(database),target(find_material_target(db,logical)),lit_mode(lit),object_color_mode(object_color),replay_profile(profile) {}
    [[noreturn]] void reject(std::string_view reason,const Node& n={}) const {
        throw Error(lit_mode?"unsupported_starfield_lit_material":"unsupported_starfield_base_map",std::string(reason),Json::Object{{"preview_expression",lit_mode?"reference-studio-ggx-v1":"checked-reference-base-map-v1"},{"target_db_id",target},{"source_value",value_json(db,n)},{"source_sha256",file.source.sha256}});
    }
    void guard(bool ok,std::string_view label) {if(!ok)reject(label);guards.push_back(Json::Object{{"guard",label},{"passed",true}});}
    void fact(std::string_view label,Json effective,const Node& raw,std::string_view source) {
        decisions.push_back(Json::Object{{"decision",label},{"effective",std::move(effective)},
            {"authority",raw?(raw->inheritance.empty()?"observed-local":"observed-inherited"):"reference-constructor or previously consumed value; NOT observed"},
            {"raw_input_state",raw?"nonnull":"raw-null/absent; no handler write"},{"raw_value",value_json(db,raw)},{"reference_source",source}});
    }
    void default_fact(std::string_view label,Json value,std::string_view source) {fact(label,std::move(value),{},source);}
    bool boolean(const Node& n,bool previous,std::string_view label,std::string_view source) {
        if(n) {if(n->ref!=0xffffff10U||!std::holds_alternative<bool>(n->scalar))reject("bool field has wrong typed schema",n);previous=std::get<bool>(n->scalar);}
        fact(label,previous,n,source);return previous;
    }
    double number(const Node& n,double previous,std::string_view label,std::string_view source,bool clamp=false) {
        if(n) {if(n->ref!=0xffffff11U||!n->nonfinite.empty()||!std::holds_alternative<double>(n->scalar))reject("float dependency is nonfinite or has wrong type",n);previous=std::get<double>(n->scalar);if(clamp)previous=std::clamp(previous,0.0,1.0);}
        fact(label,previous,n,source);return previous;
    }
    std::string text(const Node& n,std::string previous,std::string_view label,std::string_view source) {
        if(n) {if(n->kind!="string")reject("String dependency has wrong typed schema",n);previous=n->c_string;if(!is_valid_utf8(previous))reject("source C-string is not UTF-8",n);}
        fact(label,previous,n,source);return previous;
    }
    bool consumes(const Event& e) const {
        if(lit_mode&&db.type(e.db)=="TextureSet"&&named(e.name,{"BSMaterial::TextureFile","BSMaterial::MRTextureFile","BSMaterial::TextureReplacement","BSMaterial::MaterialParamFloat"}))return true;
        return relevant(db.type(e.db),e)&&(e.name!="BSMaterial::BlendModeComponent"||mode_objects.contains(e.db));
    }
    void refresh() {
        auto events=db.events(selected);
        evaluated=replay(db,selected,events,[this](const Event& e){return consumes(e);},replay_profile);
    }
    void require_blend_mode(uint32_t id) {for(auto n:db.chain(id))mode_objects.insert(n);refresh();}
    State object(uint32_t id,std::string_view expected) {
        guard(db.has(id)&&db.type(id)==expected,"required typed terminal identity matches");
        size_t before=selected.size();db.add_bases(id,selected);
        if(selected.size()!=before)refresh();
        return evaluated.states.at(id); // retain immutable nodes across later lazy replays
    }
    uint32_t id_field(const Node& n,uint32_t previous,std::string_view required,uint32_t owner,const Component& component) {
        if(n) {if(n->kind!="db_id"||!std::holds_alternative<uint64_t>(n->scalar))reject("link field is not BSComponentDB2::ID",n);previous=uint32_t(std::get<uint64_t>(n->scalar));if(previous&&db.type(previous)!=required)reject("effective typed ID target has wrong/missing terminal identity",n);}
        fact(component.name,previous,n,"matcomps.cpp typed ID dispatch; full terminal identity");
        links.push_back(Json::Object{{"source_db_id",owner},{"class_name",component.name},{"slot",component.slot},{"raw_state",n?"observed ID":"null child; no handler write"},{"effective_target_db_id",previous?Json(previous):Json()},{"required_terminal_type",required},{"origin",n?origin_json(n->origin):Json()}});return previous;
    }
    uint32_t link_from(const State& state,uint32_t owner,std::string_view name,std::string_view required) {
        uint32_t result=0;default_fact(name,Json(),"material.cpp:95-110 reference null pointer");
        for(const auto& c:state.components) if(c.name==name)result=id_field(at(c.value,0),result,required,owner,c);
        return result;
    }
    void ignored_component(uint32_t id,const Component& c,std::string_view why) {
        Json row=Json::Object{{"db_id",id},{"class_name",c.name},{"slot",c.slot},{"reason",why},{"typed_value",value_json(db,c.value)}};
        if(c.value&&c.value->kind=="opaque-directory") {row["payload_state"]="qualified-directory-opaque";row["application_disposition"]="reference handler no-op; NOT engine semantics";}
        ignored.push_back(std::move(row));
    }
    void controller_component(const Component& component) const {
        if((replay_profile!=ReplayProfile::empty_controller_static_v1&&replay_profile!=ReplayProfile::empty_controller_static_v2)||!lit_mode||!object_color_mode)
            reject("Controller static reference requires explicit object-purpose replay profile",component.value);
        const auto& n=component.value;
        if(component.payload_skipped||!n||n->name!="BSBind::ControllerComponent")
            reject("Controller payload was not qualified by structural replay",n);
        if(n->kind=="qualified-empty-controller") {
            if(!n->empty_controller||n->controller_default_reset)
                reject("qualified Controller is missing its exclusive source descriptor",n);
        } else if(n->kind=="reference-unapplied-controller-default") {
            if(!n->controller_default_reset||n->empty_controller)
                reject("Controller reference marker is missing its exclusive Copy provenance",n);
        } else reject("unqualified Controller kind in object-purpose application",n);
        // A's dedicated serializer validates/owns the specialized descriptor;
        // never reinterpret either kind as scalar=0, a generic Ref or List.
        (void)value_json(db,n);
    }
    Json controller_audit() const {
        Json::Array sources,resets,effective;
        size_t source_bytes=0,source_tokens=0,source_chunks=0,objt_events=0,diff_events=0,objt_bytes=0,diff_bytes=0;
        for(const auto& event:evaluated.events)if(event.event.name=="BSBind::ControllerComponent") {
            // Decoded.value is the effective basis, not necessarily an observed
            // payload of this event. A DIFF can retain the unknown fresh marker.
            const auto& root=db.chunks.at(event.event.ordinal);
            size_t expected_bytes=0,expected_tokens=0,expected_chunks=0;
            if(root.tag=="OBJT") {
                sources.push_back(empty_controller_event_json(db,event));
                expected_bytes=17;expected_tokens=5;expected_chunks=2;++objt_events;
            } else if(root.tag=="DIFF") {
                check(replay_profile==ReplayProfile::empty_controller_static_v2,"unsupported_selected_type","empty Controller DIFF requires v2");
                // This dedicated serializer separates the two wire tokens,
                // zero field writes and the unchanged effective_basis.
                sources.push_back(empty_controller_diff_event_json_v2(db,event));
                expected_bytes=6;expected_tokens=2;expected_chunks=1;++diff_events;
            } else check(false,"unsupported_selected_type","unqualified Controller event tag in application audit");
            size_t body_bytes=0;std::set<size_t> chunks;
            for(const auto& token:event.tokens) {body_bytes+=token.width;chunks.insert(token.ordinal);}
            check(body_bytes==expected_bytes&&event.tokens.size()==expected_tokens&&chunks.size()==expected_chunks,
                "field_roundtrip","qualified Controller event lost its tag-specific body/chunk/token proof");
            source_bytes+=body_bytes;source_tokens+=event.tokens.size();source_chunks+=chunks.size();
            if(root.tag=="OBJT")objt_bytes+=body_bytes;else diff_bytes+=body_bytes;
        }
        for(const auto& reset:evaluated.controller_resets)resets.push_back(controller_reset_json(db,reset));
        for(const auto& [id,state]:evaluated.states)for(size_t i=0;i<state.components.size();++i) {
            const auto& component=state.components[i];if(component.name!="BSBind::ControllerComponent")continue;
            controller_component(component);
            effective.push_back(Json::Object{{"db_id",id},{"class_name",component.name},{"slot",component.slot},{"component_order",i},
                {"payload_state",component.value->kind=="reference-unapplied-controller-default"?
                    "reference-unapplied-controller-default; NOT wire/typed-consumed":"qualified-empty-controller-typed-consumed"},
                {"value_role","effective-basis; event wire observations and field writes are separate"},
                {"value",value_json(db,component.value)}});
        }
        if(sources.empty()&&resets.empty()&&effective.empty())return {};
        check((replay_profile==ReplayProfile::empty_controller_static_v1||replay_profile==ReplayProfile::empty_controller_static_v2)&&lit_mode&&object_color_mode,
            "unsupported_selected_type","Controller audit outside explicit object-purpose profile");
        return Json::Object{{"profile",replay_profile==ReplayProfile::empty_controller_static_v2?"empty-controller-static-v2":"empty-controller-static-v1"},{"authority","reference-not-game"},
            {"reference_commit","380631a408c54f82bfbd70786c75e8bfa4945ecb"},
            {"cdb_source",Json::Object{{"logical_path",file.source.logical_path},{"bytes",file.source.size},{"sha256",file.source.sha256}}},
            {"source_event_count",sources.size()},{"source_typed_body_bytes",source_bytes},{"opaque_controller_body_bytes",0},
            {"objt_event_count",objt_events},{"objt_typed_body_bytes",objt_bytes},
            {"empty_diff_event_count",diff_events},{"empty_diff_typed_body_bytes",diff_bytes},
            {"source_token_count",source_tokens},{"source_chunk_count",source_chunks},
            {"source_events",std::move(sources)},{"copy_reset_count",resets.size()},{"copy_resets",std::move(resets)},
            {"effective_components",std::move(effective)},
            {"application_handler","not-applied-reference-handler-no-op"},{"animation_evaluation","not-evaluated"},
            {"default_field_boundary","allocator-field-values-not-observed"},
            {"scope","qualified source decoding and reference fresh-copy markers only; NOT game animation or REFR XLMS support"}};
    }
    Json unconsumed_layer(uint32_t id) {
        // Evidence-only best effort. Never feeds decisions or rejects the RGB
        // reduction because an inactive dependency is unsupported.
        Json row=Json::Object{{"layer_db_id",id},{"consumed_for_rgb",false},{"scope","typed graph evidence only; optional failures retained"}};
        try {
            std::set<uint32_t> closure;for(auto child:db.subtree(id))db.add_bases(child,closure);
            Replay r;Graph g;
            for(size_t i=0;;++i) {check(i<max_selected,"cdb_budget","optional evidence closure");r=replay(db,closure,db.events(closure));g=graph(db,r,id);if(g.needed.empty())break;for(auto n:g.needed)db.add_bases(n,closure);}
            Json::Array objects;
            for(const auto& [n,state]:r.states) {Json::Array components;for(const auto& c:state.components)components.push_back(Json::Object{{"class_name",c.name},{"slot",c.slot},{"value",value_json(db,c.value)}});objects.push_back(Json::Object{{"db_id",n},{"terminal_type",db.type(n)},{"components",std::move(components)}});}
            row["objects"]=std::move(objects);row["graph"]=graph_json(g);row["state"]="decoded-unconsumed";
        } catch(const Error& e) {row["state"]="unsupported-unconsumed";row["error_code"]=e.code();row["reason"]=e.what();}
        Json::Array raw;
        try {std::set<uint32_t> ids;for(auto n:db.subtree(id))db.add_bases(n,ids);for(const auto& e:db.events(ids)) {const auto& c=db.chunks[e.ordinal];raw.push_back(Json::Object{{"db_id",e.db},{"class_name",e.name},{"slot",uint16_t(e.key)},{"ordinal",e.ordinal},{"offset",c.payload()},{"bytes",c.size}});}}
        catch(const Error& e) {row["raw_inventory_error"]=e.code();}
        row["raw_event_inventory"]=std::move(raw);return row;
    }
};
unsigned enum_value(Consumer& c,const Node& n,unsigned previous,std::initializer_list<std::string_view> names,std::string_view label) {
    if(n) {auto s=c.text(n,"",label,"matcomps.cpp exact source enum");auto it=std::find(names.begin(),names.end(),s);if(it==names.end())c.reject("unknown active source enum",n);previous=unsigned(it-names.begin());}
    else c.fact(label,previous,{},"reference-constructor enum; null does not overwrite");return previous;
}

float viewer_color_linear(float value) {
    // DDSTexture16::srgbExpand, ddstxt16.hpp:425-433 at 380631a4.
    // Normalized 0..1 FLOAT input, NOT FloatVector4's 0..255 helper or IEC.
    // Volatile scalar steps preserve the specified binary32 evaluation order
    // even under contraction/optimization; alpha is never sent through here.
    volatile float squared=value*value;
    volatile float fourth=squared*-0.13984761f;
    volatile float third=value*0.58740202f;
    volatile float quadratic=third+0.50849240f;
    volatile float combined=fourth+quadratic;
    volatile float polynomial=combined*squared;
    volatile float linear=value*0.04395319f;
    return polynomial+linear;
}
void project_object_color(Consumer& c,const State& material,const std::array<double,4>& tint,unsigned color_flags,bool identity,StarfieldLitMaterial& output) {
    std::array<float,4> encoded,converted;
    for(size_t i=0;i<4;++i) {encoded[i]=float(tint[i]);converted[i]=i==3?encoded[i]:viewer_color_linear(encoded[i]);}
    auto& transform=output.color_transform;
    // These are renderer operation values, deliberately NOT raw mode indices.
    if(!identity) {
        transform.operation=(color_flags&1)?LitColorOperation::lerp:LitColorOperation::multiply;
        transform.linear_tint=converted;
    }
    // Canonical identity stays {identity,{1,1,1,0}} so the shader skips all tint
    // arithmetic. Actual authored RGB/weight still have owned output evidence.
    Json::Array order;
    for(size_t i=0;i<material.components.size();++i) {
        const auto& p=material.components[i];
        if(named(p.name,{"BSMaterial::Color","BSMaterial::MaterialOverrideColorTypeComponent","BSMaterial::ParamBool"}))
            order.push_back(Json::Object{{"source_order",i},{"class_name",p.name},{"slot",p.slot},{"raw",value_json(c.db,p.value)}});
    }
    transform.evidence=Json::Object{{"authority","reference-not-game"},{"raw_component_source_order",std::move(order)},
        {"reference_constructor_tint",Json::Array{1,1,1,0}},{"reference_constructor_raw_mode",1},
        {"effective_raw_mode",color_flags&1},{"raw_mode_names",Json::Array{"Multiply","Lerp"}},
        {"operation",uint32_t(transform.operation)},{"identity_canonical",identity},{"shader_arithmetic_skipped",identity},
        {"encoded_float_tint",Json::Array{encoded[0],encoded[1],encoded[2],encoded[3]}},
        {"linear_float_tint_before_identity",Json::Array{converted[0],converted[1],converted[2],converted[3]}},
        {"runtime_linear_tint",Json::Array{transform.linear_tint[0],transform.linear_tint[1],transform.linear_tint[2],transform.linear_tint[3]}},
        {"rgba8_quantized",false},{"alpha_role","Lerp weight only; not opacity"},
        {"conversion","normalized float DDSTexture16::srgbExpand polynomial; binary32 order; alpha unchanged"},
        {"reference_source","material.cpp:102-109; matcomps.cpp:1137-1144; ddstxt16.hpp:425-433; glcontext.cpp uni4srgb_l; stf_default.frag:401-408 at 380631a4"},
        {"game_shader_claim",false}};
}

// This is a typed consumer projection, not a second CDB parser or an inspection
// JSON adapter. The same Database/replay instance supplies the old safety gates
// and the new channel payloads. Component insertion order is handler order.
void project_lit_channels(Consumer& c,uint32_t set_id,const State& set,StarfieldLitMaterial& out,bool decal_admitted,bool opacity_admitted) {
    constexpr std::array<unsigned,5> slots{0,1,3,4,5};
    constexpr std::array<std::string_view,5> roles{"color","normal","roughness","metalness","occlusion"};
    constexpr std::array<uint32_t,21> defaults{
        0xff000000U,0xffff8080U,0xffffffffU,0xff000000U,0xff000000U,0xffffffffU,
        0xff000000U,0xff000000U,0xff000000U,0xff808080U,0xff000000U,0xff808080U,
        0xff000000U,0xff000000U,0xff808080U,0xff808080U,0xff808080U,0xff000000U,
        0xff000000U,0xffffffffU,0xff808080U};
    std::array<std::string,21> paths;
    auto packed=defaults;
    std::array<bool,21> enabled{};
    std::array<Node,21> path_raw{},replacement_raw{};
    Json::Array order;
    double normal_strength=1;Node strength_raw;
    c.default_fact("TextureSet.normal_strength",1,"material.cpp:114-125 floatParam=1 reference constructor; NOT observed");
    for(size_t i=0;i<set.components.size();++i) {
        const auto& p=set.components[i];const auto slot=p.slot;
        order.push_back(Json::Object{{"component_order",i},{"class_name",p.name},{"slot",slot},{"raw",value_json(c.db,p.value)}});
        if(p.name=="BSMaterial::MaterialParamFloat") {
            strength_raw=at(p.value,0);
            normal_strength=c.number(strength_raw,normal_strength,"TextureSet.normal_strength","matcomps.cpp:1836-1848 TextureSet has ONE floatParam, clamp 0..1",true);
        } else if(named(p.name,{"BSMaterial::TextureFile","BSMaterial::MRTextureFile"})) {
            if(slot>=paths.size()) {c.ignored_component(set_id,p,"reference TextureSet handler ignores slot>=21");continue;}
            // TextureFile must not even interpret its path when a preceding
            // handler has already bound a nonempty path. MR always may write.
            if(p.name=="BSMaterial::TextureFile"&&!paths[slot].empty())continue;
            auto raw=at(p.value,0);if(!raw)continue;
            paths[slot]=texture_path(c.text(raw,"","TextureSet.path","matcomps.cpp:2240-2274 readMRTextureFile; source insertion order"));
            if(!paths[slot].empty())paths[slot]=normalize_logical_path(paths[slot]);
            path_raw[slot]=raw;
        } else if(p.name=="BSMaterial::TextureReplacement") {
            if(slot>=packed.size()) {c.ignored_component(set_id,p,"reference TextureSet replacement ignores slot>=21");continue;}
            enabled[slot]=c.boolean(at(p.value,0),enabled[slot],"TextureSet.replacement_enabled","matcomps.cpp:1455-1463 null Enabled retains prior mask bit; ctor mask=0");
            auto color=at(p.value,1),vector=at(color,0);
            if(color&&color->name!="BSMaterial::Color")c.reject("replacement Color has wrong typed schema",color);
            if(vector) {
                if(vector->name!="XMFLOAT4"||vector->children.size()!=4)c.reject("replacement Color.Value must be XMFLOAT4",vector);
                std::array<float,4> rgba;
                for(size_t channel=0;channel<4;++channel)
                    rgba[channel]=float(c.number(at(vector,channel),double((packed[slot]>>(8*channel))&255)/255.0,"TextureSet.replacement_channel","matcomps.cpp:1116-1128 retained packed channel then RGBA8 packing",true));
                packed[slot]=packed_color(rgba);
            }
            replacement_raw[slot]=p.value;
        } else if(p.name=="BSBind::ControllerComponent")c.controller_component(p);
        else if(named(p.name,{"BSComponentDB::CTName","BSMaterial::MipBiasSetting","BSMaterial::TextureResolutionSetting","BSMaterial::TextureSetKindComponent","BSMaterial::ParamBool"})) {
            c.ignored_component(set_id,p,"not evaluated by this reference channel sampler; no game shader claim");
        } else c.reject("unclassified TextureSet component in lit subset",p.value);
    }
    if(out.decal)out.decal->opacity_path=paths[2];
    Json curvature;
    // Extra TextureSet channels outside the five sampled ones are not sampled by this reference
    // projection. They are recorded and ignored instead of rejecting the whole material: the
    // projection makes no claim about them, and nothing is invented in their place.
    Json::Array ignored_channels;
    for(size_t slot=0;slot<paths.size();++slot) {
        if(std::find(slots.begin(),slots.end(),slot)!=slots.end())continue;
        if(c.object_color_mode&&slot==9) {
            c.guard(paths[slot].empty(),"object reference permits only fileless slot9 curvature; nonempty path unsupported");
            Json::Array source_order,color_sources;bool observed_color=false;
            const auto raw_color=at(at(replacement_raw[slot],1),0);
            for(size_t channel=0;channel<4;++channel) {
                const auto raw=at(raw_color,channel);observed_color=observed_color||bool(raw);
                color_sources.push_back(Json::Object{{"channel",channel},{"raw",value_json(c.db,raw)},
                    {"authority",raw?(raw->inheritance.empty()?"observed-local":"observed-inherited"):"reference constructor; no handler write, NOT observed"}});
            }
            for(size_t i=0;i<set.components.size();++i) {
                const auto& p=set.components[i];
                if(p.slot==9&&named(p.name,{"BSMaterial::TextureFile","BSMaterial::MRTextureFile","BSMaterial::TextureReplacement"}))
                    source_order.push_back(Json::Object{{"source_order",i},{"class_name",p.name},{"raw",value_json(c.db,p.value)}});
            }
            curvature=Json::Object{{"disposition","reference-viewer-unconsumed-curvature"},{"texture_set_db_id",set_id},{"slot",9},
                {"effective_path",paths[slot]},{"raw_path",value_json(c.db,path_raw[slot])},{"reference_constructor_path",""},
                {"raw_replacement",value_json(c.db,replacement_raw[slot])},{"effective_enabled",enabled[slot]},
                {"effective_replacement_mask_bit",enabled[slot]?512:0},{"reference_constructor_mask",0},
                {"reference_constructor_packed_rgba8",defaults[slot]},{"effective_packed_rgba8",packed[slot]},
                {"packed_color_source",observed_color?"observed color fields with retained constructor channels":"reference constructor; color channel fields null or absent, NOT observed"},
                {"color_channel_sources",std::move(color_sources)},
                {"source_order",std::move(source_order)},{"evaluated",false},{"file_loaded",false},
                {"reference_source","renderer.cpp:462-512,535-536 binds only slots0..8 for one layer; material.cpp:15-16 at 380631a4"},
                {"authority","reference-not-game"},{"game_shader_claim",false}};
            continue;
        }
        ignored_channels.push_back(Json::Object{{"texture_set_slot",slot},
            {"effective_path",paths[slot]},{"replacement_enabled",enabled[slot]},
            {"sampled",false},{"authority","reference-not-game"},
            {"disposition","unconsumed extra channel; recorded, never sampled or defaulted"}});
    }
    // Owner ruling 2026-12-10 (same class as decal/opacity/vertex tint, and the standing
    // "admit and degrade rather than refuse the object" rule): a material with neither a
    // base-color DDS nor an authored replacement colour is a constant-colour surface. Refusing it
    // dropped whole objects from the scene, so the surface is projected with a neutral white base
    // colour -- which the material's own Layer0 tint transform still modulates -- and the
    // degradation is recorded. The colour is never presented as observed.
    const bool constant_color_surface=c.object_color_mode&&paths[0].empty()&&!enabled[0];
    c.fact("root.constant_color_surface",constant_color_surface,{},
        "owner ruling: no base-color DDS and no authored replacement; project a neutral white base colour and record it instead of refusing the object");
    if(!constant_color_surface) {
        if(c.object_color_mode)c.guard(!paths[0].empty()||enabled[0],"object color requires actual DDS path or enabled authored replacement; no reference default/failure fallback");
        else c.guard(!paths[0].empty(),"lit color requires an actual DDS path, never a replacement/default file");
    }
    for(size_t role=0;role<slots.size();++role) {
        const auto slot=slots[role];auto& binding=out.bindings[role];
        binding.logical_path=paths[slot];
        binding.kind=!paths[slot].empty()?LitBindingKind::texture:enabled[slot]?LitBindingKind::authored_constant:LitBindingKind::reference_default;
        std::array<float,4> rgba;
        const auto bits=enabled[slot]?packed[slot]:defaults[slot];
        for(size_t channel=0;channel<4;++channel)rgba[channel]=float((bits>>(8*channel))&255)/255.0f;
        if(role==0) {
            for(size_t channel=0;channel<3;++channel)binding.constant[channel]=rgba[channel]<=0.04045f?rgba[channel]/12.92f:std::pow((rgba[channel]+0.055f)/1.055f,2.4f);
            binding.constant[3]=rgba[3];
            // Keep the accepted legacy texture binding's UNUSED constant and
            // evidence exactly IEC. Only the new authored-constant policy opts
            // into the reference viewer polynomial (after RGBA8 quantization).
            if(c.object_color_mode&&binding.kind==LitBindingKind::authored_constant)
                for(size_t channel=0;channel<3;++channel)binding.constant[channel]=viewer_color_linear(rgba[channel]);
        } else if(role==1) {
            if(binding.kind==LitBindingKind::reference_default)binding.constant={0,0,1,1};
            else {const float x=rgba[0]*2-1,y=rgba[1]*2-1;binding.constant={x,y,std::sqrt(std::max(1-x*x-y*y,0.0f)),1};}
        } else binding.constant={rgba[0],0,0,1};
        binding.evidence=Json::Object{{"role",roles[role]},{"texture_set_slot",slot},
            {"authority",binding.kind==LitBindingKind::texture?"observed effective file; actual load required":binding.kind==LitBindingKind::authored_constant?"observed effective Enabled bit; color may retain reference constructor channels":"reference-constructor/default; NOT observed"},
            {"effective_path",binding.logical_path},{"raw_path",value_json(c.db,path_raw[slot])},
            {"replacement_enabled",enabled[slot]},{"raw_replacement",value_json(c.db,replacement_raw[slot])},
            {"reference_constructor_replacement_mask",0},{"reference_constructor_packed_rgba8",defaults[slot]},
            {"effective_replacement_packed_rgba8",packed[slot]},
            {"replacement_applied",binding.kind==LitBindingKind::authored_constant},
            {"constant_used",binding.kind!=LitBindingKind::texture},
            {"conversion",role==0?"clamp/nearest-even RGBA8 pack, sRGB RGB to linear":role==1?"replacement RGBA8 XY to signed; reference default is exact flat (0,0,1); BC5 SNORM files already signed":"clamp/nearest-even RGBA8 pack, linear R; no sRGB"},
            {"normal_z_policy",role==1?Json("reference-studio shader reconstructs Z after strength; not game shader semantics"):Json()},
            {"binding_verified",false},{"failure_fallback",false},{"diagnostic_override",Json()},
            {"reference_source","material.cpp:9-23,114-125; matcomps.cpp:1116-1128,1447-1463,2240-2274 at 380631a4"}};
        if(c.object_color_mode&&role==0&&binding.kind==LitBindingKind::authored_constant) {
            binding.evidence["conversion"]="clamp/nearest-even RGBA8 pack then normalized DDSTexture16::srgbExpand polynomial RGB; alpha unpacked unchanged";
            binding.evidence["color_reference_source"]="glproperty.cpp:896-907 mode2; ddstxt16.hpp:425-433 at 380631a4";
        }
        if(role==0&&constant_color_surface) {
            // A fileless authored constant is the only shape the assembler accepts for a layer
            // colour without a DDS, so the neutral degrade rides that channel and says so.
            binding.kind=LitBindingKind::authored_constant;
            binding.constant={1.0f,1.0f,1.0f,1.0f};
            binding.evidence["constant_color_surface"]=true;
            binding.evidence["authority"]="owner ruling: constant-colour surface; neutral white base colour, no base-color DDS and no authored replacement";
            binding.evidence["conversion"]="none; neutral white is a shader-domain constant, not a decoded colour";
            binding.evidence["color_reference_source"]="diagnostic neutral white; NOT an observed colour and NOT a reference constructor default";
        }
    }
    out.normal_strength=float(normal_strength);
    out.evidence=Json::Object{{"mode","reference-studio-ggx-v1"},{"authority","reference-not-game"},
        {"normal_strength",Json::Object{{"effective",out.normal_strength},{"raw",value_json(c.db,strength_raw)},
            {"reference_default",1},{"authority",strength_raw?"observed-local-or-inherited":"reference constructor; NOT observed"},
            {"diagnostic_override",Json()},{"source","material.cpp:117; matcomps.cpp:1836-1848 at 380631a4"}}},
        {"texture_set_component_order",std::move(order)},{"ignored_unconsumed_channels",std::move(ignored_channels)},
        {"decal_admitted_as_opaque",decal_admitted},{"opacity_admitted_as_opaque",opacity_admitted},
        {"constant_color_surface",constant_color_surface},
        {"engine_lighting_claim",false},{"complete_pbr_claim",false},
        {"game_shader_claim",false},{"diagnostic_overrides_applied",false}};
    if(c.object_color_mode)out.evidence["unconsumed_curvature"]=std::move(curvature);
}
}
} // namespace bgs::scene::sfmat

namespace bgs::scene {
namespace {
StarfieldBaseMap project_material_common(sfmat::Consumer& c,const FileData& file,const std::string& logical,const StarfieldBaseMapContext& context,StarfieldLitMaterial* lit) {
    using namespace sfmat;
    c.guard(context.static_lighting_property,"caller verified static BSLighting/no controllers/no AlphaProperty, BS>=170 reset alpha=1 refraction=false");
    c.guard(context.vertex_count>0&&(context.uv1_count==0||context.uv1_count==context.vertex_count)&&(context.uv2_count==0||context.uv2_count==context.vertex_count)&&(context.color_count==0||context.color_count==context.vertex_count),"typed mesh attribute counts are coherent");
    State root=c.object(c.target,"LayeredMaterial");
    bool two_sided=false,has_opacity=false,dither=false,is_decal=false,projected_parallax=false;
    unsigned shader=31,route=0;double threshold=1.0/3.0;
    StarfieldDecal decal;bool planet=false,projected_decal=false;
    bool emissive=false,layered_emissive=false;
    std::array<uint32_t,6> layers{};std::array<uint32_t,5> blenders{};
    c.default_fact("root.two_sided",false,"material.cpp:27-41 flags=0");
    c.default_fact("root.has_opacity",false,"material.cpp:27-41 flags=0");
    c.default_fact("root.shader_model",31,"material.cpp:32 BaseMaterial constructor, NOT Unknown fallback");
    c.default_fact("root.shader_route",0,"material.cpp:41 Deferred");
    c.default_fact("root.alpha_threshold",threshold,"material.cpp:31");
    Json::Array root_order;
    for(size_t order=0;order<root.components.size();++order) {
        const auto& p=root.components[order];root_order.push_back(Json::Object{{"class_name",p.name},{"slot",p.slot},{"component_order",order},{"origin",p.value?origin_json(p.value->origin):Json()}});
        if(p.name==directory_component) {
            if(!p.value||p.value->kind!="opaque-directory"||!p.value->opaque_directory)c.reject("Directory metadata was not qualified by structural replay",p.value);
            c.ignored_component(c.target,p,"reference handler no-op; NOT engine semantics; opaque USER/Map bodies not decoded");
        }
        else if(p.name=="BSBind::ControllerComponent")c.controller_component(p);
        else if(p.name=="BSMaterial::LayerID"&&p.slot<layers.size())layers[p.slot]=c.id_field(at(p.value,0),layers[p.slot],"Layer",c.target,p);
        else if(p.name=="BSMaterial::BlenderID"&&p.slot<blenders.size())blenders[p.slot]=c.id_field(at(p.value,0),blenders[p.slot],"Blender",c.target,p);
        else if(p.name=="BSMaterial::ShaderModelComponent") {
            auto n=at(p.value,0);
            if(n) {auto s=c.text(n,"","root.shader_model_name","mat_dump.cpp:49-115");auto found=std::find(std::begin(shader_names),std::end(shader_names),s);if(found==std::end(shader_names)||s=="Unknown")c.reject("unknown ShaderModel is not reducible",n);shader=unsigned(found-std::begin(shader_names));two_sided=((1ULL<<shader)&0xf060000000000000ULL)!=0;
                c.fact("root.shader_model",shader,n,"mat_dump.cpp:49-115 exact name index");
                c.fact("root.two_sided",two_sided,n,"matcomps.cpp:2034-2058 ShaderModel replaces TwoSided bit");}
        } else if(p.name=="BSMaterial::ParamBool"&&p.slot==0)two_sided=c.boolean(at(p.value,0),two_sided,"root.two_sided","matcomps.cpp:1075-1080 root ParamBool[0], component insertion order");
        else if(p.name=="BSMaterial::ShaderRouteComponent")route=enum_value(c,at(p.value,0),route,{"Deferred","Effect","PlanetaryRing","PrecomputedScattering","Water"},"root.shader_route");
        else if(p.name=="BSMaterial::AlphaSettingsComponent") {
            has_opacity=c.boolean(at(p.value,0),has_opacity,"root.has_opacity","matcomps.cpp:1660-1674");
            threshold=c.number(at(p.value,1),threshold,"root.alpha_threshold","matcomps.cpp:1669 clamp 0..1",true);
            dither=c.boolean(at(p.value,4),dither,"root.dither","matcomps.cpp:1673-1674");
        } else if(p.name=="BSMaterial::EffectSettingsComponent")c.reject("Effect handler activates effect/alpha blending",p.value);
        else if(p.name=="BSMaterial::OpacityComponent")c.reject("active opacity component is outside opaque subset",p.value);
        else if(p.name=="BSMaterial::DecalSettingsComponent") {
            is_decal=c.boolean(at(p.value,0),is_decal,"root.is_decal","matcomps.cpp:681-705");
            if(c.object_color_mode) {
                planet=c.boolean(at(p.value,3),planet,"root.decal_planet","DecalSettings.IsPlanet");
                projected_decal=c.boolean(at(p.value,4),projected_decal,"root.decal_projected","DecalSettings.IsProjected");
                decal.overall_alpha=float(c.number(at(p.value,1),decal.overall_alpha,"root.decal_alpha","DecalSettings.MaterialOverallAlpha",true));
                if(const auto mask=at(p.value,2)) {
                    if(mask->ref!=0xffffff0dU||!std::holds_alternative<uint64_t>(mask->scalar))c.reject("Decal WriteMask must be uint32",mask);
                    decal.write_mask=uint32_t(std::get<uint64_t>(mask->scalar));
                    c.fact("root.decal_write_mask",decal.write_mask,mask,"DecalSettings.WriteMask");
                }
            }
            auto projected=at(at(p.value,5),0);projected_parallax=c.boolean(projected,projected_parallax,"root.projected_parallax","matcomps.cpp:1049");
        } else if(p.name=="BSMaterial::LayeredEdgeFalloffComponent") {
            auto mask=at(p.value,4);if(mask&&mask->bits&7)c.reject("active edge falloff changes alpha/RGB",mask);
            c.ignored_component(c.target,p,"inactive edge falloff; not used in opaque baseMap");
        } else if(named(p.name,{"BSMaterial::VegetationSettingsComponent"})) {
            if(c.boolean(at(p.value,0),false,"root.vegetation_enabled","material.cpp flags=0; matcomps.cpp:1548-1562"))c.reject("active vertex animation/vegetation",p.value);
        } else if(lit&&named(p.name,{"BSMaterial::LayeredEmissivityComponent","BSMaterial::EmissiveSettingsComponent"})) {
            auto& active=p.name=="BSMaterial::LayeredEmissivityComponent"?layered_emissive:emissive;
            active=c.boolean(at(p.value,0),active,"root.emissive_enabled","material.cpp flags=0; matcomps.cpp:401-443,504-520; null retains flag");
            c.ignored_component(c.target,p,"raw emissivity retained; only disabled effective flags admitted, no emissive lighting");
        } else if(lit&&named(p.name,{"BSMaterial::TranslucencySettingsComponent","BSMaterial::DetailBlenderSettingsComponent"}))c.reject("translucency/detail blending is outside the lit subset",p.value);
        else if(named(p.name,{"BSComponentDB::CTName","BSMaterial::LayerID","BSMaterial::BlenderID","BSMaterial::LODMaterialID","BSMaterial::LevelOfDetailSettings","BSMaterial::LayeredEmissivityComponent","BSMaterial::EmissiveSettingsComponent","BSMaterial::TranslucencySettingsComponent","BSMaterial::DetailBlenderSettingsComponent","BSMaterial::ParamBool"}))c.ignored_component(c.target,p,"not an RGB writer or source-ignored slot in this static opaque baseMap expression; not a full shader claim");
        else c.reject("unclassified active root component",p.value);
    }
    // 12 = 1LayerStandardDecal, the dominant static-architecture model in the shipped data.
    c.guard(shader==11||shader==12||shader==21||shader==27||shader==30||shader==31||shader==54,
        std::string("ShaderModel is not in the checked static standard/BaseMaterial/TwoSided subset: ")+
        std::string(shader<std::size(shader_names)?shader_names[shader]:"<out of range>"));
    c.guard(route==0,"shader route is Deferred");
    // Owner ruling 2026-12-10: decal- and opacity-flagged static materials project their base
    // color/PBR as an OPAQUE surface. Decal projection and blending are not implemented; the
    // consumer decides alpha from the DDS alpha channel (alpha-scissor). Both are recorded.
    c.fact("root.decal_admitted_as_opaque",is_decal,{},
        "owner ruling: decal materials project as opaque base color; no decal blending claim");
    c.fact("root.opacity_admitted_as_opaque",has_opacity,{},
        "owner ruling: opacity-flagged materials keep their bindings; consumer decides alpha");
    c.guard(!projected_parallax,"material has projected parallax");
    c.guard(!dither,"material has dither enabled");
    unsigned mask=0;for(size_t i=0;i<layers.size();++i)if(layers[i])mask|=1U<<i;
    if(lit) {c.guard(mask==1,"lit layer mask must equal 1; later RGB-disabled layers can still write PBR channels");c.guard(!emissive&&!layered_emissive,"no active emissive or layered emissivity");}
    unsigned count=std::countr_one(mask&0x3fU);c.guard(count>0,"layerMask has nonempty continuous prefix from bit0");
    Json::Array unused;
    for(unsigned i=1;i<count;++i) {
        unsigned mode=3;bool rgb=true;Node last_bool;
        c.default_fact("later_layer.blend_color",true,"material.cpp:85 Blender constructor");
        c.default_fact("later_layer.blend_mode",3,"renderer.cpp:465-471 missing Blender uses None; existing Blender ctor Linear=0");
        if(blenders[i-1]) {
            auto blender=c.object(blenders[i-1],"Blender");mode=0;
            for(const auto& p:blender.components) {
                if(p.name=="BSMaterial::ParamBool"&&p.slot==0) {last_bool=at(p.value,0);rgb=c.boolean(last_bool,rgb,"later_layer.blend_color","matcomps.cpp:1062-1073 Blender bool[0], NOT root TwoSided");}
            }
            if(rgb) {c.require_blend_mode(blenders[i-1]);for(const auto& p:c.object(blenders[i-1],"Blender").components)if(p.name=="BSMaterial::BlendModeComponent")mode=enum_value(c,at(p.value,0),mode,{"Linear","Additive","PositionContrast","None","CharacterCombine","Skin"},"later_layer.blend_mode");}
        }
        if(mode!=3&&rgb)c.reject("later layer writes RGB; multi-layer mixing is not representable by LocalMaterial",last_bool);
        auto row=c.unconsumed_layer(layers[i]);row["layer_slot"]=i;row["blender_db_id"]=blenders[i-1]?Json(blenders[i-1]):Json();row["blend_mode"]=rgb?Json(mode):Json();row["blend_mode_state"]=rgb?"consumed":"not required: RGB disabled independently of mode";row["blend_color"]=rgb;row["rgb_write_disabled_by"]=mode==3?"source blendMode None":"observed/reference effective Blender bool[0]=false";if(blenders[i-1])row["unconsumed_blender_details"]=c.unconsumed_layer(blenders[i-1]);unused.push_back(std::move(row));
    }
    for(unsigned i=count;i<layers.size();++i)if(layers[i]) {auto row=c.unconsumed_layer(layers[i]);row["layer_slot"]=i;row["rgb_write_disabled_by"]="outside layerMask continuous prefix";unused.push_back(std::move(row));}
    auto layer=c.object(layers[0],"Layer");auto mat_id=c.link_from(layer,layers[0],"BSMaterial::MaterialID","Material");c.guard(mat_id!=0,"Layer0 has material; no error-color/default-material fallback");
    auto material=c.object(mat_id,"Material");auto set_id=c.link_from(material,mat_id,"BSMaterial::TextureSetID","TextureSet");c.guard(set_id!=0,"Layer0 has texture set; no default-texture fallback");
    std::array<double,4> tint{1,1,1,0};unsigned color_flags=1;bool animated=false;
    c.default_fact("Layer0.tint",Json::Array{1,1,1,0},"material.cpp:102-109 reference Material constructor");
    c.default_fact("Layer0.color_mode_flags",1,"material.cpp:105 Lerp, no vertex tint");
    c.default_fact("Layer0.flipbook",false,"material.cpp:106");
    for(const auto& p:material.components) {
        if(p.name=="BSMaterial::Color") {auto v=at(p.value,0);if(v&&v->name!="XMFLOAT4")c.reject("Color.Value must be XMFLOAT4",v);for(size_t i=0;i<4;++i)tint[i]=c.number(at(v,i),tint[i],"Layer0.tint_channel","matcomps.cpp:1137-1144, readXMFLOAT4 clamp",true);}
        else if(p.name=="BSMaterial::MaterialOverrideColorTypeComponent")color_flags=(color_flags&2)|enum_value(c,at(p.value,0),color_flags&1,{"Multiply","Lerp"},"Layer0.tint_mode");
        else if(p.name=="BSMaterial::ParamBool"&&p.slot==0)color_flags=(color_flags&1)|(unsigned(c.boolean(at(p.value,0),(color_flags&2)!=0,"Layer0.use_vertex_tint","matcomps.cpp:1081-1085 Material ParamBool[0], NOT root/Blender bool"))<<1);
        else if(p.name=="BSMaterial::FlipbookComponent")animated=c.boolean(at(p.value,0),animated,"Layer0.flipbook","matcomps.cpp:564-580");
    }
    // Owner ruling 2026-12-10 (same class as decal/opacity): a material that depends on vertex
    // color tint still has a well-defined base-color binding, so it is admitted with the tint
    // recorded as NOT applied instead of refusing the whole surface. LocalMaterial carries no
    // vertex colors, so no tint is invented here.
    c.fact("root.vertex_tint_admitted_unmodulated",(color_flags&2)!=0,{},
        "owner ruling: vertex-color tint dependency is recorded but not applied; base color is projected unmodulated");
    c.guard(!animated,"no active flipbook/UV animation");
    bool identity=(color_flags&1)?tint[3]==0:(tint[0]==1&&tint[1]==1&&tint[2]==1);
    if(c.object_color_mode)project_object_color(c,material,tint,color_flags,identity,*lit);
    else c.guard(identity,"Layer0 tint operation is mathematically identity");
    auto uv_id=c.link_from(layer,layers[0],"BSMaterial::UVStreamID","UVStream");
    std::array<double,2> scale{1,1},offset{};unsigned channel=1,address=0;
    c.default_fact("Layer0.uv.scale",Json::Array{1,1},"material.cpp:128-133 / renderer.cpp:538-540");
    c.default_fact("Layer0.uv.offset",Json::Array{0,0},"material.cpp:128-133");
    c.default_fact("Layer0.uv.channel",1,"material.cpp:132 One");c.default_fact("Layer0.uv.address",0,"material.cpp:131 Wrap");
    if(uv_id)for(const auto& p:c.object(uv_id,"UVStream").components) {
        if(p.name=="BSMaterial::Scale"||p.name=="BSMaterial::Offset") {auto v=at(p.value,0);if(v&&v->name!="XMFLOAT2")c.reject("UV vector must be XMFLOAT2",v);auto& values=p.name=="BSMaterial::Scale"?scale:offset;for(size_t i=0;i<2;++i)values[i]=c.number(at(v,i),values[i],p.name,"matcomps.cpp:984-993,1273-1282");}
        else if(p.name=="BSMaterial::Channel")channel=enum_value(c,at(p.value,0),channel,{"Zero","One","Two","Three"},"Layer0.uv.channel");
        else if(p.name=="BSMaterial::TextureAddressModeComponent")address=enum_value(c,at(p.value,0),address,{"Wrap","Clamp","Mirror","Border"},"Layer0.uv.address");
    }
    c.guard(channel<=1,"first UV channel required; UV2/Three not mapped by Vertex20 even if present");
    c.guard(context.uv1_count==context.vertex_count,"selected mesh supplies UV1 for every vertex");
    c.guard(address<=1,"Wrap or Clamp required; Mirror/Border not representable");
    auto set=c.object(set_id,"TextureSet");std::string diffuse,height;
    if(lit) {
        // Only project the known single-layer mesh-decal families. Keep
        // projected/planetary and colourless non-normal masks on the old route.
        if(c.object_color_mode&&shader==12&&is_decal&&has_opacity&&!planet&&!projected_decal&&
           (decal.normal_only()||(decal.write_mask&7u)==7u))lit->decal=decal;
        project_lit_channels(c,set_id,set,*lit,is_decal,has_opacity);diffuse=lit->bindings[0].logical_path;
    } else for(const auto& p:set.components) {
        if(named(p.name,{"BSMaterial::TextureFile","BSMaterial::MRTextureFile"})) {
            auto n=at(p.value,0);if(!n)continue;std::string path=c.text(n,"",p.slot==0?"Layer0.diffuse":"Layer0.height","matcomps.cpp:readTextureFile/readMRTextureFile; filebuf.cpp:188-227");
            auto& out=p.slot==0?diffuse:height;if(p.name=="BSMaterial::MRTextureFile"||out.empty())out=texture_path(path);
        }
    }
    // No file resolution here. A nonempty height binding could cause parallax
    // if binding succeeds; do not assume it will fail and become harmless.
    c.guard(height.empty(),"no active Layer0 height/parallax texture dependency");
    if(!c.object_color_mode)c.guard(!diffuse.empty(),"nonempty Layer0 diffuse path; assembler must prove actual DDS bind (no replacement fallback)");
    LocalMaterial output;output.source=file.source;output.diffuse_logical=c.object_color_mode&&diffuse.empty()?"":normalize_logical_path(diffuse);output.root_template="checked-reference-base-map-v1";
    output.uv_scale={float(scale[0]),float(scale[1])};output.uv_offset={float(offset[0]),float(offset[1])};output.wrap_u=output.wrap_v=address==0;
    output.alpha=1;output.alpha_blend=false;output.alpha_test=false;output.two_sided=two_sided;output.z_test=true;output.z_write=true;
    Json::Array skipped_events;
    for(const auto& e:c.db.events(c.selected)) {
        const auto disposition=c.evaluated.dispositions.at(e.ordinal);
        if(disposition==PayloadDisposition::consumer_skipped||disposition==PayloadDisposition::source_ignored) {
            const auto& chunk=c.db.chunks[e.ordinal];skipped_events.push_back(Json::Object{{"db_id",e.db},{"class_name",e.name},{"slot",uint16_t(e.key)},{"offset",chunk.payload()},{"bytes",chunk.size},{"reason",disposition==PayloadDisposition::source_ignored?"source-ignored root; not decoded or defaulted":"not an effective RGB/opaque/UV dependency; not loaded or defaulted"}});
        }
    }
    for(const auto& d:c.evaluated.directory_events)skipped_events.push_back(directory_event_json(c.db,d));
    Json::Array structural_copies,structural_components;
    for(const auto& copy:c.evaluated.copies)structural_copies.push_back(copy_json(copy));
    for(const auto& [id,state]:c.evaluated.states)for(size_t i=0;i<state.components.size();++i) {
        const auto& component=state.components[i];Json::Array ordinals;for(auto n:component.ordinals)ordinals.emplace_back(n);
        const char* payload_state=component.value&&component.value->kind=="opaque-directory"?"qualified-directory-opaque":component.payload_skipped?"opaque-unconsumed; NOT raw-zero or constructor default":"typed-consumed";
        if(component.name=="BSBind::ControllerComponent") {
            c.controller_component(component);
            payload_state=component.value->kind=="reference-unapplied-controller-default"?
                "reference-unapplied-controller-default; NOT wire/typed-consumed":"qualified-empty-controller-typed-consumed";
        }
        structural_components.push_back(Json::Object{{"db_id",id},{"class_name",component.name},{"slot",component.slot},{"component_order",i},{"event_ordinals",std::move(ordinals)},{"payload_state",payload_state}});
    }
    Json evidence=Json::Object{{"preview_expression","checked-reference-base-map-v1"},{"source_sha256",file.source.sha256},{"logical_material",logical},{"target_db_id",c.target},{"shader_model",shader},{"shader_model_name",shader_names[shader]},{"shader_route",route},{"layer_mask",mask},{"continuous_layer_count",count},{"first_layer_db_id",layers[0]},{"material_db_id",mat_id},{"texture_set_db_id",set_id},{"uv_stream_db_id",uv_id?Json(uv_id):Json()},{"effective_two_sided",two_sided},{"effective_color_flags",color_flags},{"effective_has_opacity",has_opacity},{"effective_alpha_threshold",threshold},{"root_component_consumption_order",std::move(root_order)},{"decisions",std::move(c.decisions)},{"guards",std::move(c.guards)},{"typed_links",std::move(c.links)},{"unconsumed_layers",std::move(unused)},{"unconsumed_components",std::move(c.ignored)},{"unconsumed_event_ranges",std::move(skipped_events)},{"diffuse_binding_verified",false},{"diffuse_binding_obligation","assembler must load actual normalized diffuse; no white/error/replacement fallback"},{"translucent",false},{"depth_authority","static BSLighting reset alpha=1/refraction=false at BS>=170; glshape.cpp:503-508; renderer.cpp:214-219,605-615 non-effect"},{"full_shader",false},{"lighting_or_pbr_evaluated",false},{"scene_scope","selected-geometry-only"},{"whole_weapon_claim",false}};
    evidence["structural_replay"]=Json::Object{{"all_valid_event_structural_effects_preserved",true},{"base_copies",std::move(structural_copies)},{"components",std::move(structural_components)},{"skipped_payload_count",c.evaluated.skipped_payload_events.size()}};
    if(!c.evaluated.directory_events.empty()) {
        Json::Array metadata;for(const auto& d:c.evaluated.directory_events)metadata.push_back(directory_event_json(c.db,d));
        evidence["directory_metadata_events"]=std::move(metadata);
        evidence["structural_replay"]["directory_opaque_event_count"]=c.evaluated.directory_events.size();
    }
    // No new fields at all for the previously accepted Controller-free domain.
    if(auto controller=c.controller_audit();controller!=Json{})evidence["controller_static_reference"]=std::move(controller);
    if(c.object_color_mode) {
        evidence["diffuse_binding_obligation"]="assembler must load every nonempty color DDS even when Lerp weight=1; otherwise only the enabled authored constant is consumed, never a default or failure fallback";
        evidence["scene_scope"]="retained-object-material-request";
    }
    output.metadata=evidence;return {std::move(output),std::move(evidence)};
}
} // namespace
StarfieldBaseMap project_starfield_base_map(const FileData& file,std::string_view logical_material,const StarfieldBaseMapContext& context) {
    const auto logical=normalize_logical_path(logical_material);sfmat::Database db(file);sfmat::Consumer c(file,db,logical);
    return project_material_common(c,file,logical,context,nullptr);
}
StarfieldLitMaterial project_starfield_lit_material(const FileData& file,std::string_view logical_material,const StarfieldBaseMapContext& context) {
    const auto logical=normalize_logical_path(logical_material);sfmat::Database db(file);sfmat::Consumer c(file,db,logical,true);
    StarfieldLitMaterial lit;auto base=project_material_common(c,file,logical,context,&lit);
    // Evidence is output-only. No runtime decision reads a Json field.
    lit.base=std::move(base.material);lit.base.root_template="reference-studio-ggx-v1";
    lit.evidence["base_safety_projection"]=std::move(base.evidence);
    lit.base.metadata=lit.evidence;return lit;
}
std::vector<StarfieldLitMaterial> project_starfield_object_lit_materials(const FileData& file,std::span<const StarfieldLitMaterialRequest> requests) {
    // Admission happens before parsing even a malformed CDB, and before reserve.
    if(requests.empty()||requests.size()>4096)throw Error("invalid_arguments","Object material batch requires 1..4096 requests");
    sfmat::Database db(file); // ONE database per batch; no cached Consumer/context.
    std::vector<StarfieldLitMaterial> results;results.reserve(requests.size());
    for(size_t i=0;i<requests.size();++i) {
        const auto& request=requests[i];
        try {
            const auto logical=normalize_logical_path(request.logical_material);
            sfmat::Consumer c(file,db,logical,true,true,sfmat::ReplayProfile::empty_controller_static_v2);
            StarfieldLitMaterial lit;auto base=project_material_common(c,file,logical,request.context,&lit);
            lit.base=std::move(base.material);lit.base.root_template="reference-studio-ggx-v1";
            lit.evidence["base_safety_projection"]=std::move(base.evidence);
            lit.evidence["color_transform"]=lit.color_transform.evidence;
            lit.evidence["logical_material"]=logical;
            lit.evidence["material_policy"]="authored-object-color-v1; reference-not-game";
            lit.base.metadata=lit.evidence;
            // All Nodes/Database views have been serialized to owned Json data;
            // results contain only owned values, strings and source descriptors.
            results.push_back(std::move(lit));
        } catch(const Error& error) {
            // Preserve typed cause. No partial results escape this call.
            throw Error(error.code(),error.what(),Json::Object{{"request_ordinal",i},
                {"logical_material",request.logical_material},{"cause_code",error.code()},{"cause",error.context()}});
        }
    }
    return results;
}
StarfieldLitMaterial sfmat::lit_surface::project_legacy_object_request(sfmat::Database& db,const StarfieldLitMaterialRequest& request) {
    // New variant dispatch reuses the exact anonymous legacy consumer. Do not
    // extract/reimplement its handlers, widen its flat domain, or catch/retry.
    const auto& file=db.input;const auto logical=normalize_logical_path(request.logical_material);
    sfmat::Consumer c(file,db,logical,true,true,sfmat::ReplayProfile::empty_controller_static_v2);
    StarfieldLitMaterial lit;auto base=project_material_common(c,file,logical,request.context,&lit);
    lit.base=std::move(base.material);lit.base.root_template="reference-studio-ggx-v1";
    lit.evidence["base_safety_projection"]=std::move(base.evidence);
    lit.evidence["color_transform"]=lit.color_transform.evidence;
    lit.evidence["logical_material"]=logical;
    lit.evidence["material_policy"]="authored-object-color-v1; reference-not-game";
    lit.base.metadata=lit.evidence;return lit;
}
}
