#include "two_layer_fixture.hpp"
#include <iostream>
#include <limits>
#include <type_traits>
#include <cfenv>
#include <fstream>
#include <iomanip>
#include <optional>
#include <sstream>

using namespace two_layer_fixture;
namespace {
size_t checks{};
void require(bool ok,const char* why) {++checks;if(!ok)throw std::runtime_error(why);}
template<class F>void rejects(F&& fn,size_t ordinal=0) {
    try {fn();}catch(const Error& error) {
        const auto text=error.context().dump();
        require(text.find("\"request_ordinal\":"+std::to_string(ordinal))!=std::string::npos,"request identity missing from atomic rejection");
        require(text.find("cause_code")!=std::string::npos,"typed cause missing");return;
    }
    throw std::runtime_error("unsupported two-layer source accepted");
}
OpaqueTwoLayerProjection two(TwoLayerTiny& f,StarfieldBaseMapContext ctx=two_context()) {
    auto output=project(f,ctx);require(output.size()==1&&std::holds_alternative<OpaqueTwoLayerProjection>(output[0]),"two-layer route missing");
    return std::get<OpaqueTwoLayerProjection>(std::move(output[0]));
}
void complete_family_and_lifetime() {
    OpaqueTwoLayerProjection p;
    {TwoLayerTiny f;p=two(f);}
    require(p.raster.root_template=="reference-opaque-two-layer-v1"&&p.raster.diffuse_logical.empty(),"two-layer raster must not mirror Layer0 diffuse");
    require(p.layers[0].bindings[0].logical_path=="textures/tests/l0-color.dds"&&p.layers[1].bindings[1].logical_path=="textures/tests/l1-normal.dds","both layer dependencies lost");
    require(p.layers[1].bindings[0].kind==LitBindingKind::authored_constant&&p.layers[1].bindings[0].logical_path.empty(),"fileless enabled layer1 color did not become authored constant");
    require(p.layers[1].bindings[0].evidence.dump().find("4288585374")!=std::string::npos,"actual packed0xff9e9e9e candidate absent");
    require(p.blender_mask.purpose==ScalarMaskPurpose::blender&&p.detail_mask.purpose==ScalarMaskPurpose::global_detail,"mask purposes collapsed");
    require(p.blender_mask.logical_path=="textures/tests/blender-mask.dds"&&p.detail_mask.logical_path=="textures/tests/detail-mask.dds","two masks or seven resource names lost");
    require(p.detail_enabled&&p.blender.use_detail_mask&&p.blender.use_vertex_mask,"source gate handlers not applied");
    require(p.layers[0].uv.scale.x==1&&p.layers[0].uv.scale.y==1&&p.layers[1].uv.scale.x==1.5f&&p.layers[1].uv.scale.y==1.5f&&p.detail_mask.uv.scale.x==4&&p.detail_mask.uv.scale.y==4&&p.blender_mask.uv.scale.x==1&&p.blender_mask.uv.scale.y==1,"independent source UV scales L0=1/L1=1.5/detail4/blender1 lost");
    require(p.layers[1].evidence.dump().find("\"material_db_id\":108")!=std::string::npos,"Material-owned zero MaterialID disconnected the Layer link");
    require(p.evidence.dump().find("reference-not-game")!=std::string::npos&&p.evidence.dump().find("binding_verified\":false")!=std::string::npos,"DTO lifetime/qualification boundary not owned or honest");
}
void export_three_layer_order_and_bounds() {
    const auto project=[&](bool wrong_second_mode,bool fourth) {
        TwoLayerTiny f;f.object(112,3);f.object(113,2);
        f.add(100,f.layer,word(112),2);f.add(112,f.material,word(TwoLayerTiny::second_material));
        f.add(100,f.blender,word(113),1);f.add(113,f.blend_mode,string(wrong_second_mode?"Linear":"PositionContrast"));
        f.add(113,f.mr,string("tests/upper-mask.dds"));f.shader_value(fourth?"4LayerStandard":"3LayerStandard");
        if(fourth)f.add(100,f.layer,word(112),3);
        auto file=f.build();const StarfieldLitMaterialRequest r{std::string(query),two_context()};
        std::shared_ptr<sfmat::Database> cache;
        rejects([&]{project_starfield_object_surface_materials(file,std::span(&r,1));});
        return detail::project_starfield_object_surface_materials_cached(file,std::span(&r,1),cache).at(0);
    };
    const auto good=project(false,false);
    const auto* t=std::get_if<OpaqueTwoLayerProjection>(&good);
    require(t&&t->third_layer&&t->blender_mask.logical_path=="textures/tests/blender-mask.dds"&&
        t->third_layer->mask.logical_path=="textures/tests/upper-mask.dds","three layers must keep both independent stage masks in the authored order");
    require(std::holds_alternative<StarfieldLitMaterial>(project(true,false)),"unknown 3-layer stage must not masquerade as PositionContrast");
    require(std::holds_alternative<StarfieldLitMaterial>(project(false,true)),"four authored layers stay outside the proven limit");
}
void export_two_layer_admission_and_fallback() {
    TwoLayerTiny f;
    const auto file=f.build();
    const StarfieldLitMaterialRequest request{std::string(query),two_context()};
    std::shared_ptr<sfmat::Database> cache;
    auto result=detail::project_starfield_object_surface_materials_cached(file,std::span(&request,1),cache);
    require(std::holds_alternative<OpaqueTwoLayerProjection>(result.at(0)),"export must retain a qualified two-layer material");
    auto missing_rgba=request;missing_rgba.context.color_count=0;
    result=detail::project_starfield_object_surface_materials_cached(file,std::span(&missing_rgba,1),cache);
    const auto& projected=std::get<StarfieldLitMaterial>(result.at(0));
    require(projected.degradation_reason=="two_layer->layer0","unqualified upper layer must keep a labeled Layer0 fallback");
    require(projected.bindings[0].logical_path=="textures/tests/l0-color.dds"&&
            projected.bindings[1].logical_path=="textures/tests/l0-normal.dds"&&
            projected.bindings[2].logical_path=="textures/tests/l0-rough.dds",
            "only Layer0 color, normal and roughness may survive the reduction");
}
void constructors_and_ordered_handlers() {
    TwoLayerTiny a;a.blender_float(2,0.25f);a.blender_float(3,0.2f);a.blender_float(4,0.75f);
    a.add(105,a.color_channel,string("Blue"));a.blender_bool(0,false);a.blender_bool(1,false);a.blender_bool(2,false);a.blender_bool(3,false);a.blender_bool(4,false);a.blender_bool(5,false);a.blender_bool(6,false);a.blender_bool(7,false);
    auto p=two(a);
    require(p.blender.position==0.25f&&p.blender.effective_contrast_uniform==0.2f&&p.blender.mask_intensity==0.75f,"contrast must be the clamped stored uniform, not 1-x");
    require(!p.blender.channels.color&&!p.blender.channels.metalness&&!p.blender.channels.roughness&&!p.blender.channels.normal&&!p.blender.channels.occlusion,"channel bool0/1/2/3/6 mapping wrong");
    require(p.blender.normal_mode==TwoLayerNormalMode::normalized_lerp&&p.blender.vertex_channel==MaskColorChannel::blue&&!p.blender.use_vertex_mask&&!p.blender.use_detail_mask,"bool4/5/7 or color-channel mapping wrong");
    // Even disabled masks/channels retain every nonempty source dependency.
    require(!p.blender_mask.logical_path.empty()&&!p.detail_mask.logical_path.empty()&&!p.layers[1].bindings[1].logical_path.empty(),"disabled/zero-weight input silently dropped resources");
    TwoLayerTiny noop;noop.add(105,noop.blend_float,floats({0.2f}),3);auto unchanged=two(noop);
    require(unchanged.blender.position==0.5f&&unchanged.blender.effective_contrast_uniform==1&&unchanged.blender.mask_intensity==1,"BlendParamFloat no-op changed constructor uniforms");
    require(unchanged.blender.channels.color&&unchanged.blender.channels.metalness&&unchanged.blender.channels.roughness&&unchanged.blender.channels.normal&&unchanged.blender.channels.occlusion,"absent source bools were treated as observed false");
    require(unchanged.blender.evidence.dump().find("constructor-reference-not-observed")!=std::string::npos,"absent source constructor proof missing");
    TwoLayerTiny clamp;clamp.blender_float(3,-2);clamp.blender_float(2,2);auto bounded=two(clamp);
    require(bounded.blender.effective_contrast_uniform==0&&bounded.blender.position==1,"finite handler clamp wrong");
    for(float bad:{std::numeric_limits<float>::quiet_NaN(),std::numeric_limits<float>::infinity()}) {TwoLayerTiny invalid;invalid.blender_float(3,bad);rejects([&]{two(invalid);});}
}
void replacement_and_tint_domains() {
    // Slice 5: an upper layer whose color binding is absent (no file, no enabled authored
    // constant) borrows the base layer color instead of rejecting the material. The borrow is
    // recorded and no reference default is invented.
    TwoLayerTiny disabled;disabled.layer1_replacement(false,{0.2f,0.4f,0.6f,1});auto borrowed=two(disabled);
    require(borrowed.layers[1].evidence.dump().find("\"color_fallback_used\":true")!=std::string::npos,
            "layer1 color fallback was not recorded");
    require(!borrowed.layers[0].bindings[0].logical_path.empty()&&
            borrowed.layers[1].bindings[0].logical_path==borrowed.layers[0].bindings[0].logical_path&&
            borrowed.layers[1].bindings[0].kind==borrowed.layers[0].bindings[0].kind,
            "layer1 color did not borrow the base layer binding");
    // A layer1 color whose replacement entry is gone and whose null Enabled retains the prior
    // mask bit still has no effective color binding, so it takes the same recorded borrow.
    TwoLayerTiny stored;stored.entries.erase(std::remove_if(stored.entries.begin(),stored.entries.end(),[&](const Tiny::Entry& e){return e.db==stored.second_set&&e.ref==stored.replacement&&e.key==0;}),stored.entries.end());
    stored.null_enabled(0,{0.1f,0.2f,0.3f,1});stored.entries.back().db=stored.second_set;
    auto stored_borrow=two(stored);
    require(stored_borrow.layers[1].evidence.dump().find("\"color_fallback_used\":true")!=std::string::npos,
            "null-retained replacement did not take the recorded color borrow");
    TwoLayerTiny file;file.layer1_replacement(true,{1,1,1,1});file.add(file.second_set,file.mr,string("tests/declared-missing-color.dds"));auto p=two(file);
    require(p.layers[1].bindings[0].kind==LitBindingKind::texture&&p.layers[1].bindings[0].logical_path=="textures/tests/declared-missing-color.dds","nonempty path fell back to replacement");
    require(p.layers[1].bindings[0].evidence.dump().find("binding_verified\":false")!=std::string::npos,"source projection pretended the declared file loaded");
    TwoLayerTiny tint;tint.add(tint.second_material,tint.color,floats({0.744325995f,0.2f,0.3f,0}));tint.add(tint.second_material,tint.mode,string("Multiply"));auto transformed=two(tint);
    require(transformed.layers[1].color_transform.operation==LitColorOperation::multiply&&std::bit_cast<uint32_t>(transformed.layers[1].color_transform.linear_tint[0])==0x3f03841eU,"material tint was packed to RGBA8 or used IEC instead of the frozen polynomial");
    TwoLayerTiny priority;priority.add(103,priority.texture,string("tests/ignored.dds"));require(two(priority).layers[0].bindings[0].logical_path=="textures/tests/l0-color.dds","TextureFile overwrote a prior nonempty MR path");
    TwoLayerTiny vertex;vertex.add(vertex.second_material,vertex.param,word(1,1));rejects([&]{two(vertex);});
    TwoLayerTiny false_metal;Bytes metal=word(0,1);append(metal,floats({0,0,0,1}));false_metal.add(false_metal.second_set,false_metal.replacement,std::move(metal),4);auto honest=two(false_metal);
    require(honest.layers[1].bindings[3].kind==LitBindingKind::reference_default&&honest.layers[1].bindings[3].constant[0]==0,"explicit false metal enable became an authored black DDS");
    require(honest.layers[1].bindings[3].evidence.dump().find("typed Bool source; false is a write")!=std::string::npos,"false enable lost its source/default distinction");
    TwoLayerTiny retained;retained.null_enabled(0,{0.2f,0.3f,0.4f,1});retained.entries.back().db=retained.second_set;
    require(two(retained).layers[1].bindings[0].kind==LitBindingKind::authored_constant,"null DIFF Enabled must preserve a prior true source value");
}
void disabled_nonzero_scalar_defaults() {
    struct ScalarDefaultCase {uint16_t slot;size_t role;float expected;};
    for(const auto test:std::array<ScalarDefaultCase,3>{{{3,2,0.0f},{4,3,0.0f},{5,4,1.0f}}}) {
        TwoLayerTiny fixture;
        // Explicitly clear any file (including the fixture's roughness file).
        // Stored RGB is nonzero, but a false Enabled write must leave shader
        // rough/metal/AO defaults, not activate the packed candidate.
        fixture.add(fixture.second_set,fixture.mr,string(""),test.slot);
        Bytes value=word(0,1);append(value,floats({0.75f,0.5f,0.25f,1}));
        fixture.add(fixture.second_set,fixture.replacement,std::move(value),test.slot);
        auto projected=two(fixture);const auto& binding=projected.layers[1].bindings[test.role];
        require(binding.kind==LitBindingKind::reference_default&&binding.logical_path.empty(),"disabled stored scalar color gained binding authority");
        require(binding.constant==std::array<float,4>{test.expected,0,0,1},"disabled stored color changed reference rough0/metal0/AO1 constant");
        const auto evidence=binding.evidence.dump();
        const auto packed="\"effective_packed_rgba8\":"+std::to_string(0xff4080bfU);
        require(evidence.find(packed)!=std::string::npos&&evidence.find("raw_stored_color")!=std::string::npos,"discarded disabled color source/packed evidence");
        require(evidence.find("typed Bool source; false is a write")!=std::string::npos,"disabled scalar false was relabelled constructor absence");
    }
}
void uv_flags_and_atomicity() {
    TwoLayerTiny second;second.add(105,second.uv,word(second.blender_uv));second.add(second.blender_uv,second.channel,string("Three"));second.add(second.blender_uv,second.address,string("Clamp"));auto ctx=two_context();ctx.uv2_count=3;auto p=two(second,ctx);
    require(p.blender_mask.uv.source_channel==3&&p.blender_mask.uv.coordinates==PbrUvSet::second&&p.blender_mask.uv.address==PbrAddressMode::clamp,"UV source/effective or address mapping lost");
    TwoLayerTiny missing;missing.add(105,missing.uv,word(missing.blender_uv));missing.add(missing.blender_uv,missing.channel,string("Two"));rejects([&]{two(missing);});
    TwoLayerTiny mirror;mirror.add(104,mirror.address,string("Mirror"));rejects([&]{two(mirror);});
    TwoLayerTiny shader;shader.shader_value("2LayerEffect");rejects([&]{two(shader);});
    TwoLayerTiny third;third.add(100,third.layer,word(101),2);rejects([&]{two(third);});
    TwoLayerTiny wrong;wrong.add(106,wrong.material,word(103));
    try {two(wrong);throw std::runtime_error("wrong Layer1 terminal accepted");}
    catch(const Error& error) {require(error.context().dump().find("\"layer_ordinal\":1")!=std::string::npos,"bad second layer lost its source identity");}
    TwoLayerTiny disconnected;disconnected.add(106,disconnected.material,word(0));rejects([&]{two(disconnected);});
    TwoLayerTiny hole;hole.add(100,hole.layer,word(0),1);hole.add(100,hole.layer,word(101),2);rejects([&]{two(hole);});
    // Owner ruling 2026-12-10: opacity-flagged two-layer materials are admitted and recorded.
    TwoLayerTiny alpha;alpha.has_opacity(true);auto alpha_two=two(alpha);
    require(alpha_two.raster.metadata.dump().find("opacity_admitted_as_opaque")!=std::string::npos,
            "admitted two-layer opacity was not recorded");
    TwoLayerTiny emission;emission.add(100,emission.emissive,word(1,1));rejects([&]{two(emission);});
    TwoLayerTiny controller;controller.add(100,controller.controller,{});rejects([&]{two(controller);});
    TwoLayerTiny directory;auto dir=directory.f.cls("BSBind::DirectoryComponent",{});directory.add(100,dir,{});rejects([&]{two(directory);});
    TwoLayerTiny user;user.blender_bool(0,true);
    for(auto& [tag,bytes]:user.f.declarations)if(tag=="CLAS"&&bytes.size()>=12) {
        uint32_t ref=0;for(size_t i=0;i<4;++i)ref|=uint32_t(bytes[i])<<(8*i);if(ref==user.param)bytes[8]=4;
    }
    rejects([&]{two(user);});
    TwoLayerTiny detail;detail.detail_value(false,"tests/still-required.dds",detail.detail_uv);auto off=two(detail);
    require(!off.detail_enabled&&off.detail_mask.logical_path=="textures/tests/still-required.dds","detail disabled erased its declared mask dependency");
    TwoLayerTiny batch;constexpr auto alias="materials/tests/another.mat";batch.alias(alias,200);auto file=batch.build();
    const std::vector<StarfieldLitMaterialRequest> requests{{std::string(query),two_context()},{alias,two_context()}};
    require(project_starfield_object_surface_materials(file,requests).size()==2,"valid new batch failed");
    auto bad=requests;bad[1].context.uv1_count=0;bool returned=false;
    rejects([&]{auto partial=project_starfield_object_surface_materials(file,bad);(void)partial;returned=true;},1);
    require(!returned,"bad second request leaked partial projections");
}
void legacy_is_not_widened() {
    static_assert(std::is_same_v<decltype(project_starfield_object_lit_materials(std::declval<const FileData&>(),std::declval<std::span<const StarfieldLitMaterialRequest>>())),std::vector<StarfieldLitMaterial>>);
    LitTiny single;auto file=single.build();const StarfieldLitMaterialRequest request{std::string(query),two_context()};
    auto old=project_starfield_object_lit_materials(file,std::span(&request,1));auto fresh=project_starfield_object_surface_materials(file,std::span(&request,1));
    require(std::holds_alternative<StarfieldLitMaterial>(fresh[0])&&std::get<StarfieldLitMaterial>(fresh[0]).evidence==old[0].evidence,"legacy dispatcher changed successful JSON");
    TwoLayerTiny two;auto complex=two.build();rejects([&]{project_starfield_object_lit_materials(complex,std::span(&request,1));});
    FileData empty;try {project_starfield_object_surface_materials(empty,{});throw std::runtime_error("empty batch accepted");}catch(const Error& error){require(error.code()=="invalid_arguments","batch admission parsed malformed CDB before arguments");}
}
// Optional bounded CPU evidence producer. Numeric outputs are the actual
// production packer / source-to-DTO projector, never a test polynomial/oracle.
enum class CpuColourKind { replacement, material_tint };
struct CpuColourInput {
    std::string id,authority;
    CpuColourKind kind{};
    std::array<float,4> raw_rgba32{};
    std::optional<std::array<float,4>> scaled_lane_targets;
    std::optional<uint32_t> recorded_db_id;
};
struct CpuColourResult {
    SourceFile fixture_source;
    std::array<float,4> linear_rgba32{};
    std::optional<uint32_t> packed_word;
    uint32_t colour_operation{};
    Json production_evidence;
};
std::string hex_word(uint32_t value) {
    std::ostringstream stream;stream<<"0x"<<std::hex<<std::setfill('0')<<std::setw(8)<<value;return stream.str();
}
Json rgba_json(const std::array<float,4>& value) {
    auto result=Json::array();for(float lane:value)result.push_back(double(lane));return result;
}
Json rgba_bits(const std::array<float,4>& value) {
    auto result=Json::array();for(float lane:value)result.push_back(hex_word(std::bit_cast<uint32_t>(lane)));return result;
}
CpuColourResult capture_production_colour(const CpuColourInput& input) {
    TwoLayerTiny fixture;Bytes wire;
    if(input.kind==CpuColourKind::replacement)put(wire,1,1); // authored Enabled=true, not a GPU input
    for(float lane:input.raw_rgba32)put(wire,std::bit_cast<uint32_t>(lane));
    if(input.kind==CpuColourKind::replacement) {
        fixture.add(fixture.second_set,fixture.replacement,std::move(wire));
        fixture.add(fixture.second_set,fixture.mr,string(""));
    } else {
        fixture.add(fixture.second_material,fixture.color,std::move(wire));
        fixture.add(fixture.second_material,fixture.mode,string("Lerp"));
    }
    auto file=fixture.build();const StarfieldLitMaterialRequest request{std::string(query),two_context()};
    auto values=project_starfield_object_surface_materials(file,std::span(&request,1));
    require(values.size()==1&&std::holds_alternative<OpaqueTwoLayerProjection>(values[0]),"CPU capture did not consume the production two-layer source API");
    const auto& material=std::get<OpaqueTwoLayerProjection>(values[0]);CpuColourResult result;result.fixture_source=file.source;
    result.colour_operation=uint32_t(material.layers[1].color_transform.operation);
    if(input.kind==CpuColourKind::replacement) {
        require(material.layers[1].bindings[0].kind==LitBindingKind::authored_constant&&material.layers[1].bindings[0].logical_path.empty(),"replacement capture was not an authored fileless production binding");
        result.packed_word=bgs::scene::sfmat::packed_color(input.raw_rgba32); // exact real implementation, not a copied quantizer
        result.linear_rgba32=material.layers[1].bindings[0].constant;
        result.production_evidence=material.layers[1].bindings[0].evidence;
        require(result.production_evidence["effective_packed_rgba8"]==Json(*result.packed_word),"direct production pack and actual projector binding disagree");
    } else {
        require(material.layers[1].color_transform.operation==LitColorOperation::lerp,"unquantized tint capture lost the actual Lerp transform");
        result.linear_rgba32=material.layers[1].color_transform.linear_tint;
        result.production_evidence=material.layers[1].color_transform.evidence;
        require(result.linear_rgba32[3]==input.raw_rgba32[3],"floating tint alpha was quantized or treated as opacity");
    }
    return result;
}
Json colour_capture_row(const CpuColourInput& input,const CpuColourResult& result) {
    Json packed,bytes,scaled;
    if(result.packed_word) {
        packed=Json::Object{{"u32",*result.packed_word},{"hex",hex_word(*result.packed_word)}};
        bytes=Json::array();for(size_t i=0;i<4;++i)bytes.push_back((*result.packed_word>>(8*i))&255U);
    }
    if(input.scaled_lane_targets)scaled=rgba_json(*input.scaled_lane_targets);
    return Json::Object{{"id",input.id},{"kind",input.kind==CpuColourKind::replacement?"replacement":"material-float-tint"},
        {"source_identity",Json::Object{{"authority",input.authority},{"recorded_source_db_id",input.recorded_db_id?Json(*input.recorded_db_id):Json()},
            {"recorded_slot",input.recorded_db_id?Json(0):Json()},{"owned_fixture_material_db_id",TwoLayerTiny::second_material},
            {"owned_fixture_texture_set_db_id",TwoLayerTiny::second_set},{"fixture_logical_path",result.fixture_source.logical_path},
            {"fixture_bytes",result.fixture_source.size},{"fixture_sha256",result.fixture_source.sha256}}},
        {"input",Json::Object{{"raw_rgba32",rgba_json(input.raw_rgba32)},{"raw_rgba32_bits",rgba_bits(input.raw_rgba32)},
            {"scaled_lane_targets_rgba32",std::move(scaled)},{"scaled_lane_targets_authority",input.scaled_lane_targets?"input construction targets, NOT a production intermediate observation":"not applicable"}}},
        {"result",Json::Object{{"packed_word",std::move(packed)},{"packed_word_rgba8",std::move(bytes)},
            {"linear_rgba32",rgba_json(result.linear_rgba32)},{"linear_rgba32_bits",rgba_bits(result.linear_rgba32)},
            {"colour_operation",result.colour_operation},{"normalization_intermediate_rgba32",Json()},
            {"intermediate_status","not-exposed-by-production-DTO; no reconstructed/fake intermediate"},
            {"rgba8_quantized",input.kind==CpuColourKind::replacement},{"production_evidence",result.production_evidence}}}};
}
std::array<CpuColourInput,4> cpu_colour_inputs() {
    // These are exact input vectors, not expected numeric outputs. Real L1 is a
    // recorded source-field vector replayed into an owned memory CDB, not a new
    // read of the actual game CDB or a renderer-typed/GPU colour observation.
    const std::array<CpuColourInput,4> inputs{{
        {"actual-source-L1-fileless-64866-slot0","archived real CDB fields replayed into owned SOURCE fixture; NOT fresh CDB/GPU",CpuColourKind::replacement,{0.6190580129623413f,0.6190580129623413f,0.6190580129623413f,1.0f},{},64866U},
        {"owned-source-replacement-R201-G83-B17-A127","owned SOURCE replacement floats; NOT wire BGRA",CpuColourKind::replacement,{0.7882353067398071f,0.32549020648002625f,0.06666667014360428f,0.49803921580314636f},{},{}},
        {"owned-material-float-tint-no-8bit-quantization","owned SOURCE float tint; NOT observed real material",CpuColourKind::material_tint,{0.12345000356435776f,0.34567001461982727f,0.7890099883079529f,0.375f},{},{}},
        {"owned-pack-scaled-nearest-even-ties","owned normalized SOURCE inputs targeting scaled f32 ties; NOT a native rounding-mode assumption",CpuColourKind::replacement,{0.5f/255.0f,1.5f/255.0f,2.5f/255.0f,254.5f/255.0f},std::array<float,4>{0.5f,1.5f,2.5f,254.5f},{}}
    }};
    return inputs;
}
void cpu_colour_normalization_regressions() {
    const auto inputs=cpu_colour_inputs();
    // Fixed380631 SOURCE RN32 goldens, frozen by independent D colour02/07
    // before reading any actual CPU capture. Not actual-derived tolerances.
    const std::array<std::optional<uint32_t>,4> expected_words{0xff9e9e9eU,0x7f1153c9U,std::nullopt,0xfe020200U};
    const std::array<std::array<uint32_t,4>,4> expected_linear{{
        {0x3eaee1faU,0x3eaee1faU,0x3eaee1faU,0x3f800000U},
        {0x3f1592afU,0x3db1e5d0U,0x3bafaf34U,0x3efeff00U},
        {0x3c697096U,0x3dc925f5U,0x3f15e757U,0x3ec00000U},
        {0x00000000U,0x39c54947U,0x39c54947U,0x3f7eff00U}
    }};
    for(size_t i=0;i<inputs.size();++i) {
        const auto result=capture_production_colour(inputs[i]);
        require(result.packed_word==expected_words[i],"normalization changed the fixed pack word or quantized a floating tint");
        for(size_t channel=0;channel<4;++channel)
            require(std::bit_cast<uint32_t>(result.linear_rgba32[channel])==expected_linear[i][channel],"reference reciprocal-multiply linear/alpha bits changed");
    }
    // The same mode1 unpack contract applies to both new scalar-mask purposes,
    // without the RGB polynomial. No old single-layer consumer is changed.
    TwoLayerTiny masks;masks.add(105,masks.mr,string(""));Bytes replacement=word(1,1);
    for(float value:inputs[1].raw_rgba32)put(replacement,std::bit_cast<uint32_t>(value));
    masks.add(105,masks.replacement,std::move(replacement));
    Bytes detail=word(1,1);append(detail,string(""));put(detail,1,1);
    for(float value:inputs[1].raw_rgba32)put(detail,std::bit_cast<uint32_t>(value));
    put(detail,masks.detail_uv);masks.add(100,masks.detail_component,std::move(detail));
    const auto projected=two(masks);
    require(projected.blender_mask.kind==ScalarMaskKind::authored_constant&&projected.detail_mask.kind==ScalarMaskKind::authored_constant,"mask normalization control did not select authored constants");
    require(std::bit_cast<uint32_t>(projected.blender_mask.linear_r)==0x3f49c9cbU&&std::bit_cast<uint32_t>(projected.detail_mask.linear_r)==0x3f49c9cbU,"new scalar-mask purpose used byte division instead of fixed-reference normalization");
}
void capture_cpu_colours(const std::filesystem::path& output_path,const std::filesystem::path& source_root) {
    const auto inputs=cpu_colour_inputs();
    FrozenRootProvider source_provider(source_root,16ULL*1024*1024);
    const std::array<std::string_view,5> source_files{"src/starfield_material/lit_surface.cpp","src/starfield_material/projection.cpp",
        "src/starfield_material/internal.hpp","tests/starfield_material/two_layer_material_tests.cpp","tests/starfield_material/two_layer_fixture.hpp"};
    Json::Array pins;std::vector<std::filesystem::path> protected_inputs{source_provider.root()};
    for(const auto name:source_files) {const auto file=source_provider.read(name);protected_inputs.push_back(file->source.physical_path);
        pins.push_back(Json::Object{{"logical_path",file->source.logical_path},{"physical_path",path_to_utf8(file->source.physical_path)},{"bytes",file->source.size},{"sha256",file->source.sha256}});}
    const auto checks_before=checks;const int rounding_mode=std::fegetround();Json::Array rows;
    for(const auto& input:inputs) {
        const auto result=capture_production_colour(input);
        if(input.scaled_lane_targets)require(result.packed_word&&*result.packed_word==0xfe020200U,"production nearest-even tie policy did not yield RGBA0/2/2/254");
        rows.push_back(colour_capture_row(input,result));
    }
    require(rows.size()==4,"CPU capture roster changed");
    Json capture=Json::Object{{"schema","bgs-scene-cpu-colour-capture-v1"},{"capture_kind","actual production CPU source-to-DTO conversions"},
        {"not_a_GPU_capture",true},{"not_renderer_typed_constant_input",true},{"fresh_real_CDB_read",false},
        {"same_process_tests",Json::Object{{"existing_checks_completed",checks_before},{"capture_checks_completed",checks-checks_before},{"all_completed_without_exception",true}}},
        {"floating_environment",Json::Object{{"c_fenv_fegetround",rounding_mode},{"authority","C fenv numeric observation only; NOT full MXCSR/compiler/lowering proof"}}},
        {"source_binding_authority","caller-supplied frozen source files; not compiler/binary attestation; parent must join actual build/EXE/lib/source pins"},
        {"source_pins",std::move(pins)},
        {"production_functions",Json::Array{
            Json::Object{{"signature","uint32_t bgs::scene::sfmat::packed_color(const std::array<float,4>&)"},{"source","src/starfield_material/projection.cpp"},{"invocation","direct plus actual replacement projector; typed word joined with binding evidence"}},
            Json::Object{{"signature","float bgs::scene::sfmat::lit_surface::{anonymous}::linear_color(float)"},{"source","src/starfield_material/lit_surface.cpp"},{"invocation","only through actual project_starfield_object_surface_materials -> project_two_layer -> layer; NOT copied math"}},
            Json::Object{{"signature","std::vector<StarfieldSurfaceProjection> project_starfield_object_surface_materials(const FileData&,std::span<const StarfieldLitMaterialRequest>)"},{"source","src/starfield_material/lit_surface.cpp"},{"invocation","real production library on owned in-memory source fixture"}}}},
        {"vectors",std::move(rows)},{"independent_oracle_acceptance_performed",false},{"renderer_or_native_subprocess_invoked",false}};
    // Read/qualify every source and produce all four cases before staging output.
    OwnedOutput output(output_path,protected_inputs);
    const auto destination=output.file_path("cpu-colours.json");
    std::ofstream stream(destination,std::ios::binary);if(!stream)throw Error("io_error","cannot create owned CPU colour capture");
    stream<<capture.dump()<<'\n';stream.close();if(!stream)throw Error("io_error","cannot finish CPU colour capture");
    output.publish();std::cout<<"CAPTURE cpu-colours.json 4 vectors\n";
}
}
int main(int argc,char** argv) {try {
    const bool capture=argc==4&&std::string_view(argv[1])=="--capture-cpu-colours";
    if(!(argc==1||capture))throw Error("invalid_arguments","Usage: bgs_scene_two_layer_material_tests [--capture-cpu-colours NEW_OUTPUT_DIR FROZEN_SOURCE_ROOT]");
    complete_family_and_lifetime();export_three_layer_order_and_bounds();export_two_layer_admission_and_fallback();constructors_and_ordered_handlers();replacement_and_tint_domains();disabled_nonzero_scalar_defaults();uv_flags_and_atomicity();legacy_is_not_widened();cpu_colour_normalization_regressions();
    const auto existing_checks=checks;
    if(capture)capture_cpu_colours(path_from_utf8(argv[2]),path_from_utf8(argv[3]));
    std::cout<<"PASS "<<existing_checks<<" two-layer material checks\n";return 0;
}catch(const std::exception& error){std::cerr<<"FAIL two-layer material: "<<error.what()<<'\n';return 1;}}
