#include "bgs_scene/lit_surface.hpp" // Must be independently includable.
#include "bgs_scene/lit_render.hpp"
#include "../../src/starfield_material/lit_surface_internal.hpp"
#include "../../src/assets/lit_assembly_internal.hpp"
#include <functional>
#include <iostream>
#include <limits>
#include <type_traits>
#include <utility>

using namespace bgs::scene;
namespace {
size_t checks{};
void require(bool ok,const char* why) {++checks;if(!ok)throw std::runtime_error(why);}

static_assert(sizeof(Vertex)==20 && sizeof(ShadingFrame)==28);
static_assert(sizeof(std::array<uint8_t,4>)==4 && sizeof(Vec2)==8);
static_assert(std::is_aggregate_v<LitSurfaceInputs> && std::is_aggregate_v<StarfieldShadingMesh>);
static_assert(std::is_same_v<decltype(LitVertexStreams::rgba8),std::vector<std::array<uint8_t,4>>>);
static_assert(std::is_same_v<decltype(LitVertexStreams::uv2),std::vector<Vec2>>);
static_assert(std::is_same_v<decltype(LitSurfaceInputs::two_layer),std::shared_ptr<const OpaqueTwoLayerInputs>>);
static_assert(std::is_same_v<decltype(LitSurfaceInputs::surface_streams),std::shared_ptr<const LitVertexStreams>>);
static_assert(std::is_same_v<decltype(PbrLayerInputs::textures),std::array<std::shared_ptr<const DdsTexture>,5>>);
static_assert(std::is_same_v<decltype(ScalarMaskInputs::texture),std::shared_ptr<const DdsTexture>>);
static_assert(std::is_same_v<decltype(LitDrawView::inputs),const LitSurfaceInputs*>);
static_assert(std::is_same_v<decltype(LitDrawView::surface),const Surface*>);
static_assert(std::variant_size_v<StarfieldSurfaceProjection> == 2);
static_assert(std::is_same_v<std::variant_alternative_t<0,StarfieldSurfaceProjection>,StarfieldLitMaterial>);
static_assert(std::is_same_v<std::variant_alternative_t<1,StarfieldSurfaceProjection>,OpaqueTwoLayerProjection>);
static_assert(std::is_same_v<decltype(&project_starfield_lit_material),
    StarfieldLitMaterial(*)(const FileData&,std::string_view,const StarfieldBaseMapContext&)>);
static_assert(std::is_same_v<decltype(&project_starfield_object_lit_materials),
    std::vector<StarfieldLitMaterial>(*)(const FileData&,std::span<const StarfieldLitMaterialRequest>)>);
static_assert(std::is_same_v<decltype(&project_starfield_object_surface_materials),
    std::vector<StarfieldSurfaceProjection>(*)(const FileData&,std::span<const StarfieldLitMaterialRequest>)>);
static_assert(std::is_same_v<decltype(&read_starfield_surface_mesh),StarfieldShadingMesh(*)(const FileData&)>);
static_assert(std::is_same_v<decltype(&read_scalar_mask_dds),
    DdsTexture(*)(std::shared_ptr<const FileData>,ScalarMaskPurpose)>);
static_assert(std::is_same_v<decltype(&probe_scalar_mask_texel),
    float(*)(const DdsTexture&,ScalarMaskPurpose,uint32_t,uint32_t,uint32_t)>);
static_assert(std::is_same_v<decltype(&lit_assembly::validate_surface_input_arm),void(*)(const LitSurfaceInputs&)>);
static_assert(std::is_same_v<decltype(&lit_assembly::surface_stream_bytes),uint64_t(*)(const LitVertexStreams&)>);
static_assert(std::is_same_v<decltype(&lit_assembly::bind_scalar_mask),
    std::shared_ptr<const DdsTexture>(*)(lit_assembly::Resources&,ScalarMaskProjection&)>);
static_assert(std::is_same_v<decltype(&lit_assembly::append_surface),
    void(*)(LitAsset&,lit_assembly::Resources&,const StarfieldGeometryBinding&,uint32_t,
        StarfieldShadingMesh,StarfieldLitMaterial,bool)>);
static_assert(std::is_same_v<decltype(&lit_assembly::append_two_layer_surface),
    void(*)(LitAsset&,lit_assembly::Resources&,const StarfieldGeometryBinding&,uint32_t,
        StarfieldShadingMesh,OpaqueTwoLayerProjection)>);
static_assert(std::is_same_v<decltype(lit_assembly::Resources::mask_textures),
    std::map<std::pair<std::string,ScalarMaskPurpose>,std::shared_ptr<const DdsTexture>>>);
static_assert(std::is_same_v<decltype(lit_assembly::Resources::textures),
    std::map<std::pair<std::string,LitRole>,std::shared_ptr<const DdsTexture>>>);
static_assert(std::is_same_v<decltype(&sfmat::lit_surface::select),
    sfmat::lit_surface::Selection(*)(sfmat::Database&,const StarfieldLitMaterialRequest&)>);
static_assert(std::is_same_v<decltype(&sfmat::lit_surface::project_legacy_object_request),
    StarfieldLitMaterial(*)(sfmat::Database&,const StarfieldLitMaterialRequest&)>);
static_assert(std::is_same_v<decltype(&sfmat::lit_surface::project_two_layer),
    OpaqueTwoLayerProjection(*)(sfmat::Database&,const StarfieldLitMaterialRequest&,const sfmat::lit_surface::Selection&)>);

void defaults_and_legacy_prefix() {
    static_assert(uint32_t(LitRole::color)==0 && uint32_t(LitRole::occlusion)==4);
    static_assert(uint32_t(PbrUvSet::first)==0 && uint32_t(PbrUvSet::second)==1);
    static_assert(uint32_t(PbrAddressMode::wrap)==0 && uint32_t(PbrAddressMode::clamp)==1);
    static_assert(uint32_t(ScalarMaskPurpose::blender)==0 && uint32_t(ScalarMaskPurpose::global_detail)==1);
    static_assert(uint32_t(ScalarMaskKind::texture)==0 && uint32_t(ScalarMaskKind::authored_constant)==1 && uint32_t(ScalarMaskKind::reference_one)==2);
    static_assert(uint32_t(MaskColorChannel::red)==0 && uint32_t(MaskColorChannel::green)==1 && uint32_t(MaskColorChannel::blue)==2 && uint32_t(MaskColorChannel::alpha)==3);
    static_assert(uint32_t(TwoLayerNormalMode::additive_xy)==0 && uint32_t(TwoLayerNormalMode::normalized_lerp)==1);
    PbrUvProjection uv;
    require(uv.source_channel==1 && uv.coordinates==PbrUvSet::first && uv.address==PbrAddressMode::wrap,"default reference UV identity changed");
    require(uv.scale.x==1 && uv.scale.y==1 && uv.offset.x==0 && uv.offset.y==0 && uv.evidence==Json{},"UV defaults are unqualified owned values");
    PositionContrastProjection blender;
    require(blender.position==0.5f && blender.effective_contrast_uniform==1 && blender.mask_intensity==1,"effective contrast must not be inverted");
    require(blender.vertex_channel==MaskColorChannel::red && !blender.use_vertex_mask && !blender.use_detail_mask,"Blender constructor baseline changed");
    require(blender.channels.color && blender.channels.metalness && blender.channels.roughness && blender.channels.normal && blender.channels.occlusion,"channel defaults changed");
    require(blender.normal_mode==TwoLayerNormalMode::additive_xy && blender.evidence==Json{},"normal/default provenance changed");
    ScalarMaskProjection mask;
    require(mask.purpose==ScalarMaskPurpose::blender && mask.kind==ScalarMaskKind::reference_one && mask.linear_r==1 && mask.logical_path.empty() && mask.evidence==Json{},"mask baseline is not an observed binding");
    OpaqueTwoLayerProjection projection;
    require(!projection.detail_enabled && projection.evidence==Json{},"default detail state must remain unqualified");
    require(projection.detail_mask.purpose==ScalarMaskPurpose::blender,"builder must explicitly set global-detail purpose");
    OpaqueTwoLayerInputs bound;
    require(bound.detail_mask.projection.purpose==ScalarMaskPurpose::blender,"input defaults must not fabricate detail qualification");
    // These are the old aggregate call shapes, not a new overload or constructor.
    StarfieldLitMaterial material;material.normal_strength=0.25f;
    std::array<std::shared_ptr<const DdsTexture>,5> textures{};
    LitSurfaceInputs old{{ShadingFrame{}},material,textures};
    require(old.frames.size()==1 && old.material.normal_strength==0.25f && !old.two_layer && !old.surface_streams,"old three-field input aggregate regressed");
    StarfieldShadingMesh shading{StarfieldMesh{},std::vector<ShadingFrame>{ShadingFrame{}},Json{}};
    require(shading.frames.size()==1 && shading.surface_streams.rgba8.empty() && shading.surface_streams.uv2.empty(),"old mesh aggregate prefix regressed");
    LitRenderOptions options{RenderOptions{},StudioLighting{},LitOverrides{},LitLimits{},LitView::final};
    require(!options.two_layer_display && TwoLayerDisplaySettings{}.shape_colour_overlay,"typed display option must be opt-in with reference source-color default");
}

LitSurfaceInputs new_arm() {
    LitSurfaceInputs input;
    auto layers=std::make_shared<OpaqueTwoLayerInputs>();
    layers->detail_mask.projection.purpose=ScalarMaskPurpose::global_detail;
    input.two_layer=std::move(layers);
    input.surface_streams=std::make_shared<const LitVertexStreams>();
    return input;
}
void rejects_arm(const LitSurfaceInputs& input,const std::string& field) {
    try {lit_assembly::validate_surface_input_arm(input);}
    catch(const Error& e) {
        require(e.code()=="invalid_lit_binding","arm rejection must use invalid_lit_binding");
        return;
    }
    throw std::runtime_error("noncanonical arm accepted: "+field);
}
struct Mutation {const char* field;std::function<void(LitSurfaceInputs&)> apply;};

void canonical_empty_descriptors() {
    // This validator checks arm exclusivity ONLY. Default new layer bindings are
    // intentionally not qualified render inputs; DDS/UV/admission tests are separate.
    auto valid=new_arm();valid.frames.push_back(ShadingFrame{});
    lit_assembly::validate_surface_input_arm(valid);++checks;
    const Mutation fields[]{
        {"material.base.source.logical_path",[](auto& i){i.material.base.source.logical_path="materials/test.mat";}},
        {"material.base.source.physical_path",[](auto& i){i.material.base.source.physical_path="relative-source";}},
        {"material.base.source.size",[](auto& i){i.material.base.source.size=1;}},
        {"material.base.source.sha256",[](auto& i){i.material.base.source.sha256="source-id";}},
        {"material.base.diffuse_logical",[](auto& i){i.material.base.diffuse_logical="textures/test.dds";}},
        {"material.base.root_template",[](auto& i){i.material.base.root_template="reference-studio-ggx-v1";}},
        {"material.base.uv_scale.x",[](auto& i){i.material.base.uv_scale.x=2;}},
        {"material.base.uv_scale.y",[](auto& i){i.material.base.uv_scale.y=2;}},
        {"material.base.uv_offset.x",[](auto& i){i.material.base.uv_offset.x=1;}},
        {"material.base.uv_offset.y",[](auto& i){i.material.base.uv_offset.y=1;}},
        {"material.base.wrap_u",[](auto& i){i.material.base.wrap_u=false;}},
        {"material.base.wrap_v",[](auto& i){i.material.base.wrap_v=false;}},
        {"material.base.alpha",[](auto& i){i.material.base.alpha=0.5f;}},
        {"material.base.alpha_blend",[](auto& i){i.material.base.alpha_blend=true;}},
        {"material.base.alpha_test",[](auto& i){i.material.base.alpha_test=true;}},
        {"material.base.two_sided",[](auto& i){i.material.base.two_sided=true;}},
        {"material.base.z_write",[](auto& i){i.material.base.z_write=false;}},
        {"material.base.z_test",[](auto& i){i.material.base.z_test=false;}},
        {"material.base.metadata",[](auto& i){i.material.base.metadata=Json::object();}},
        {"material.normal_strength",[](auto& i){i.material.normal_strength=0.5f;}},
        {"material.evidence",[](auto& i){i.material.evidence=Json::object();}},
        {"material.color_transform.operation",[](auto& i){i.material.color_transform.operation=LitColorOperation::multiply;}},
        {"material.color_transform.lerp",[](auto& i){i.material.color_transform.operation=LitColorOperation::lerp;}},
        {"material.color_transform.evidence",[](auto& i){i.material.color_transform.evidence=Json::object();}},
        {"surface_streams",[](auto& i){i.surface_streams.reset();}},
        {"unknown color operation",[](auto& i){i.material.color_transform.operation=static_cast<LitColorOperation>(99);}},
        {"nonfinite normal strength",[](auto& i){i.material.normal_strength=std::numeric_limits<float>::quiet_NaN();}},
        {"nonfinite UV",[](auto& i){i.material.base.uv_offset.x=std::numeric_limits<float>::infinity();}}
    };
    for(const auto& descriptor:fields) {
        auto input=new_arm();descriptor.apply(input);rejects_arm(input,descriptor.field);
    }
    for(size_t channel=0;channel<4;++channel) {
        auto input=new_arm();input.material.color_transform.linear_tint[channel]+=0.25f;
        rejects_arm(input,"material.color_transform.linear_tint["+std::to_string(channel)+"]");
    }
    for(size_t slot=0;slot<5;++slot) {
        const std::string prefix="material.bindings["+std::to_string(slot)+"]";
        auto kind=new_arm();kind.material.bindings[slot].kind=LitBindingKind::texture;rejects_arm(kind,prefix+".kind");
        auto authored=new_arm();authored.material.bindings[slot].kind=LitBindingKind::authored_constant;rejects_arm(authored,prefix+".authored_constant");
        auto unknown=new_arm();unknown.material.bindings[slot].kind=static_cast<LitBindingKind>(99);rejects_arm(unknown,prefix+".unknown_kind");
        auto path=new_arm();path.material.bindings[slot].logical_path="textures/test.dds";rejects_arm(path,prefix+".logical_path");
        auto evidence=new_arm();evidence.material.bindings[slot].evidence=Json::object();rejects_arm(evidence,prefix+".evidence");
        auto texture=new_arm();texture.textures[slot]=std::make_shared<const DdsTexture>();rejects_arm(texture,"textures["+std::to_string(slot)+"]");
        for(size_t channel=0;channel<4;++channel) {
            auto value=new_arm();value.material.bindings[slot].constant[channel]+=0.25f;
            rejects_arm(value,prefix+".constant["+std::to_string(channel)+"]");
        }
    }
    LitSurfaceInputs legacy;legacy.material.evidence=Json::object();
    legacy.material.bindings[0].logical_path="textures/legacy.dds";
    legacy.textures[0]=std::make_shared<const DdsTexture>();
    lit_assembly::validate_surface_input_arm(legacy);++checks; // Legacy validation stays on its existing path.
    legacy.surface_streams=std::make_shared<const LitVertexStreams>();
    rejects_arm(legacy,"legacy arm with additional streams");
}

void owned_streams_and_purpose_keys() {
    LitVertexStreams streams;
    require(lit_assembly::surface_stream_bytes(streams)==0,"empty streams must have zero payload charge");
    streams.rgba8={{{201,83,17,127}}};streams.uv2={{0.25f,0.75f},{0.5f,1.0f}};
    require(lit_assembly::surface_stream_bytes(streams)==20,"RGBA8/UV2 payload must charge actual 4/8-byte elements");
    auto owned=std::make_shared<const LitVertexStreams>(streams);streams.rgba8[0][0]=0;
    require(owned->rgba8[0][0]==201 && owned->uv2[0].y==0.75f,"streams must own values, not wire spans");
    std::map<std::pair<std::string,ScalarMaskPurpose>,std::shared_ptr<const DdsTexture>> masks;
    auto texture=std::make_shared<const DdsTexture>();
    masks.emplace(std::make_pair("textures/mask.dds",ScalarMaskPurpose::blender),texture);
    masks.emplace(std::make_pair("textures/mask.dds",ScalarMaskPurpose::global_detail),texture);
    require(masks.size()==2,"same file must not collapse distinct purpose qualifications");
}
}
int main() {
    try {
        defaults_and_legacy_prefix();canonical_empty_descriptors();owned_streams_and_purpose_keys();
        std::cout<<"PASS "<<checks<<" lit surface contract checks\n";return 0;
    } catch(const std::exception& e) {std::cerr<<"FAIL lit surface contract: "<<e.what()<<'\n';return 1;}
}
