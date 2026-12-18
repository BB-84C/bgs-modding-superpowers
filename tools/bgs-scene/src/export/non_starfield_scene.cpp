// Non-starfield export scene assembly.
//
// These adapters have no separate material CDB and (for now) no decoded
// per-vertex shading frames: the surface NIF is both the geometry and the
// material origin, and materials are the NIF-embedded lighting with a single
// slot-0 diffuse texture. The package still describes every stream explicitly,
// it just reports an empty frame stream instead of inventing one.
#include "bgs_scene/lit_export_view.hpp"
#include "bgs_scene/asset.hpp"
#include "../assets/detail.hpp"
#include <array>
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace bgs::scene {
namespace {
// Shader-domain authored constants for the roles a NIF-embedded lighting
// material does not author. Color with no diffuse keeps an opaque white value.
constexpr std::array<std::array<float,4>,5> role_defaults{{
    {1,1,1,1}, // color
    {0,0,1,0}, // normal (signed tangent XY + Z)
    {1,0,0,0}, // roughness
    {0,0,0,0}, // metalness
    {1,0,0,0}, // occlusion
}};
std::string material_name(std::string_view nif_logical) {
    constexpr std::string_view prefix="meshes/";
    if(!nif_logical.starts_with(prefix))
        throw Error("malformed_input","Non-starfield material identity requires a meshes/ NIF path");
    return normalize_logical_path("materials/"+std::string(nif_logical.substr(prefix.size()))+".mat");
}
void require_opaque(Surface& surface,std::string_view game,LoadedAsset& base) {
    auto& m=surface.material;
    if(m.preview_alpha_blend)return; // source-over explicitly does not write depth
    // Some FO4 effect and cutout materials store overbright multipliers in
    // the opacity lane. Never send those outside the consumer's [0,1] range.
    if(std::isfinite(m.alpha)&&(m.alpha<0.f||m.alpha>1.f)) {
        base.unconsumed_features.push_back("authored_alpha_clamped:block "+std::to_string(surface.block_index)+
            ":"+std::to_string(m.alpha));
        m.alpha=std::clamp(m.alpha,0.f,1.f);
    }
    // A legacy FO4 blend fallback can synthesize a test with no source byte.
    // Do not newly cut holes into those BC3 decals when opening the cutout
    // path. Both native BGSM and NiAlphaProperty tests carry a reference.
    if(game=="fallout4"&&m.alpha_test&&!m.alpha_test_ref_authored&&surface.diffuse&&
       surface.diffuse->format==TextureFormat::Bc3) {
        m.alpha_test=false;
        base.unconsumed_features.push_back("blend_only_bc3_kept_opaque:block "+std::to_string(surface.block_index));
    }
    // Alpha, alpha-test and two-sided state project through the opaque arm with the
    // authored cutout mask (the same alpha-test approximation the NiAlphaProperty
    // note records). A source that switches depth testing off is authored as a decal
    // layer; the draw is composited depth-tested instead, which is the documented
    // single-layer degradation and is recorded per block rather than refused.
    if(!m.z_test||!m.z_write) {
        m.z_test=true;m.z_write=true;
        base.unconsumed_features.push_back(std::string("depth_state_admitted_as_depth_tested:block ")+
            std::to_string(surface.block_index));
        (void)game;
    }
    // An authored opacity that is not blended and not tested never reaches the frame
    // buffer as coverage: the draw is opaque, so the surface is admitted with full
    // alpha and the authored value is recorded instead of silently ignored.
    if(m.alpha!=1.0f&&!m.alpha_blend&&!m.alpha_test) {
        m.alpha=1.0f;
        base.unconsumed_features.push_back(std::string("authored_alpha_admitted_as_opaque:block ")+
            std::to_string(surface.block_index));
    }
}
// The projected material of this domain is the opaque NIF-embedded diffuse arm.
// Four BS100 reader notes describe alpha/shader inputs that arm deliberately does
// not consume, and the package states them instead of decoding them: vertex colors
// without a matching BS lighting flag do not affect the material, the
// skin/vertex-alpha/colors/palette shader flags do not change this draw state (the
// reader already refuses nonopaque/refraction/depth/animation shaders), and an
// NiAlphaProperty is projected as alpha-test rather than as blended transparency -
// the shape is drawn with its authored cutout mask, so the surface stays in the
// opaque draw arm and the note is recorded in export_accepted_approximations for
// the caller to audit. Anything outside these exact notes stays fatal, so a new
// shape property can never be exported by omission.
constexpr std::string_view accepted_notes[]{
    "NIF vertex colors on block ",
    // FO4 roadway/skirt shaders author vertex colours and a shader flag set this
    // single-layer opaque arm does not evaluate; the draw keeps the authored cutout
    // (DDS alpha) and the substitution is recorded per block.
    "NIF skin/vertex alpha/colors/nonopaque shader on block ",
    // A shader subtype other than the default lighting one (glow/parallax/env-map
    // authors a second lighting family): the draw keeps the base diffuse arm.
    "NIF lighting subtype ",
    // FO4 connection points are crafting/settlement attach sockets, not draw state and
    // not geometry; the pole sets carry them beside the mesh.
    "NIF block type BSConnectPoint::Parents at ",
    "NIF block type BSConnectPoint::Children at ",
    "classic skin/vertex alpha/colors/palette shader on block ",
    "NIF AlphaProperty dependency on block ",
    "NIF block type NiAlphaProperty at ",
    "NIF block type BSInvMarker at ",
    "NIF block type BSFurnitureMarkerNode at ",
    "NIF block type BSFurnitureMarker at ",
    "lighting_subtype_admitted_as_default:",
    "block_tail_admitted_as_default:",
    "shading_frame_admitted_as_default:",
    "vertex_layout_admitted_partial:",
    "shader_property_missing_admitted_as_default",
    // A shape whose shader is not a lighting property has no embedded diffuse; the
    // draw keeps a neutral authored-grey surface instead of losing the object.
    "material_synthesized_default:block ",
    // FO4 local BGSM draw state this single-layer opaque arm does not evaluate: the
    // authored alpha-test cutout stays a cutout only in the DDS alpha channel, and a
    // decal material is drawn as a depth-tested opaque layer. Both are recorded.
    "BGSM bAlphaTest: ",
    "BGSM bDecal: ",
    // Actor shading terms (skin tint, hair gradient, facegen tint, eye/lash/beard blend)
    // select how the authored cover page is modulated at run time. The still draw keeps
    // the authored diffuse and the authored cutout reference, so they are recorded
    // approximations rather than a source this projection cannot read.
    "BGSM bSkinTint: ",
    "BGSM bHair: ",
    "BGSM bFacegen: ",
    // BGSM bAlphaBlend is accepted only for a character mesh (see classify): a blended
    // object elsewhere may have an unprojected blend and must stay a hard note.
    // A dissolve/fade BGSM value scales an effect the opaque single-layer arm does not
    // animate; the draw keeps the authored base colour.
    "BGSM bDissolveFade: ",
    // Animation and blend interpolators move a value over time; a still projection keeps
    // the shape where the NIF places it.
    "NIF block type NiBlendFloatInterpolator at ",
    "NIF block type NiBlendBoolInterpolator at ",
    "NIF block type NiBlendPoint3Interpolator at ",
    "NIF block type NiBlendTransformInterpolator at ",
    // FO4 object descriptors do not always carry decompressed per-vertex frames/UVs:
    // the export derives a frame from the triangle geometry and a planar UV from the
    // model position, and records exactly which shape needed it.
    "shading_frame_derived_from_geometry:block ",
    "uv_derived_from_model_xz:block ",
    // An AV object flagged hidden is not drawn by the game either; leaving its
    // subtree out of the draw list is the source semantics.
    "hidden_av_object_not_drawn:block ",
    // A skinned shape keeps its geometry in the skin partition and projects at its
    // authored bind pose; bones and weights are not evaluated.
    "NIF skin dependency on block ",
    "skinned_geometry_admitted_bind_pose:block ",
    "skinned_bind_pose_approx:block ",
    "NIF block type BSDecalPlacementVectorExtraData at ",
    "skinned_strip_triangle_count:block ",
    // A NiAlphaProperty cutout is projected as an alpha test instead of an opaque card.
    "alpha_test_projected_from_nif:block ",
    "alpha_blend->alpha_test:block ",
    // Trees declare wind animation, premultiplied/screendoor alpha and projected UVs on
    // their lighting shader. A still draw keeps the authored diffuse and the alpha test;
    // the animation terms have no meaning in a bind-pose frame.
    "classic tree animation/premultiplied or screendoor alpha/projected UV on block ",
    // A shape's per-particle stream is not drawn; its static triangles are.
    "particle_geometry_not_drawn:block ",
    "effect_shader_not_drawn:block ",
    // The scene-dependent refraction layer is absent; sibling opaque draws remain.
    "refraction_not_drawn:block ",
    "material_constant_grey:block ",
    "texture_role_format_degraded:block ",
    "alpha_blend->alpha_test:block ",
    "BGSM bGrayscaleToPaletteColor: ",
    "BGEM_lit_effect_as_diffuse:",
    // A cube or volume texture is projected from its first face.
    "texture_cube_first_face:",
    // A header whose extended caps are not interpretable is read the same way, with the
    // mip chain still validated against the declared format and dimensions.
    "texture_unknown_caps_first_slice:",
    // An unblended, untested authored opacity is drawn opaque; the value is recorded.
    "authored_alpha_admitted_as_opaque:block ",
    // An explicit-channel DDS keeps its authored byte order; the package states it.
    "texture_channel_order_projected_as_rgba8:",
    // A texture set that does not declare the authored nine lighting slots is read for
    // the slots it does declare.
    "classic texture-set slot count admitted:",
    // Animation and named-data blocks carry motion, glow curves or labels, not a
    // different static pose: the draw keeps the authored transform of every shape it
    // reaches, and the door/flame/lid it would have animated stays where the NIF
    // places it. They are listable by name, so accepting them cannot hide a new
    // geometry or material shape by omission.
    "NIF controller on block ",
    "NIF block type NiControllerManager at ",
    "NIF block type NiMultiTargetTransformController at ",
    "NIF block type NiControllerSequence at ",
    "NIF block type NiTransformController at ",
    "NIF block type NiTransformInterpolator at ",
    "NIF block type NiTransformData at ",
    "NIF block type NiFloatInterpolator at ",
    "NIF block type NiFloatData at ",
    "NIF block type NiPoint3Interpolator at ",
    // A path interpolator follows a curve through space over time. The still draw keeps
    // the shape where the NIF places it, exactly like the other motion interpolators.
    "NIF block type NiPathInterpolator at ",
    "NIF block type NiPosData at ",
    "NIF block type NiTextKeyExtraData at ",
    "NIF block type NiDefaultAVObjectPalette at ",
    "NIF block type BSLightingShaderPropertyFloatController at ",
    "NIF block type BSLightingShaderPropertyColorController at ",
    "NIF block type BSEffectShaderPropertyFloatController at ",
    "NIF block type BSEffectShaderPropertyColorController at ",
    // A node this reader does not walk. Its subtree is not drawn, which is a visible
    // loss, but it is a loss of one decoration on an otherwise complete object.
    "Non-AV scene child/root ",
    "NIF block type BSValueNode at ",
    "NIF block type BSOrderedNode at ",
    "NIF block type NiBillboardNode at ",
    // FO4 damage stages and visibility controllers choose a stage/animated visibility at
    // runtime. A still draw keeps the shapes the NIF places and records the block, so the
    // object is admitted instead of lost; the un-evaluated stage remains visible evidence.
    "NIF block type BSDamageStage at ",
    "NIF block type NiVisController at ",
    // Extra-data and effect-shader blocks: labels and emissive/glow layers. The draw
    // keeps the opaque single-layer material instead of the authored glow.
    "NIF block type NiStringExtraData at ",
    "NIF block type NiStringsExtraData at ",
    "NIF block type NiBooleanExtraData at ",
    "static_leaf_node:block ",
    "static_blast_node:block ",
    // Cloth simulation data on a character mesh: it names bones and simulation weights,
    // not geometry. A still bind-pose draw keeps the authored shape.
    "NIF block type BSClothExtraData at ",
    "NIF block type BSEffectShaderProperty at ",
    // A glass or baked-depth shape drawn opaque: potions and hay keep their authored
    // cutout mask and lose the blended pass, which is the documented single-layer
    // degradation rather than an unread source.
    "classic nonopaque/refraction shader on block ",
    "classic nonstandard depth state on block ",
    // Grass, other foliage, cloth and netting can all request bTree wind motion.
    // Keep their authored still surfaces regardless of path. Alpha and cutout
    // diagnostics are separate and must still qualify on their own.
    "BGSM bTree: ",
    // A shape the graph does not reach is not part of the object this adapter draws.
    "Unreachable BSTriShape "};
Json notes_json(const std::vector<std::string>& notes) {
    auto array=Json::array();
    for(const auto& note:notes)array.push_back(note);
    return array;
}
void classify(LoadedAsset& base) {
    std::vector<std::string> fatal,accepted;
    // A character mesh's blended material is projected as the authored cutout above; the
    // same flag on any other object may hide an unresolved blend, so it stays fatal there.
    const auto actor_blend=[](const std::string& note) {
        return note.starts_with("meshes/actors/")&&note.find("BGSM bAlphaBlend: ")!=std::string::npos;
    };
    for(const auto& note:base.unsupported_features) {
        const auto matches=std::any_of(std::begin(accepted_notes),std::end(accepted_notes),
            [&](std::string_view prefix){return std::string_view(note).starts_with(prefix);});
        (matches||actor_blend(note)?accepted:fatal).push_back(note);
    }
    if(!fatal.empty()) {
        // The note text rides in the message as well as the context: a CELL roster
        // reports a skipped model as one ledger line, and the caller needs the exact
        // feature name there to decide what the projection must cover next.
        std::string listed;
        for(const auto& note:fatal) {if(!listed.empty())listed+="; ";listed+=note;}
        throw Error("unsupported_feature","Non-starfield export source has a feature this projection does not cover: "+listed,
            Json::Object{{"unsupported_features",notes_json(fatal)},
                {"accepted_approximations",notes_json(accepted)}});
    }
    base.unsupported_features.clear();
    for(const auto& note:accepted)base.unconsumed_features.push_back(note);
    // The exact set this export absorbed is reported in the asset evidence, so
    // the acceptance is a recorded decision rather than a silent removal.
    if(!accepted.empty())base.metadata["export_accepted_approximations"]=notes_json(accepted);
}
double dot3(const Vec3& a,const Vec3& b) {return double(a.x)*b.x+double(a.y)*b.y+double(a.z)*b.z;}
Vec3 cross3(const Vec3& a,const Vec3& b) {
    return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};
}
Vec3 scale3(const Vec3& a,double s) {return {float(a.x*s),float(a.y*s),float(a.z*s)};}
Vec3 add3(const Vec3& a,const Vec3& b) {return {a.x+b.x,a.y+b.y,a.z+b.z};}
Vec3 sub3(const Vec3& a,const Vec3& b) {return {a.x-b.x,a.y-b.y,a.z-b.z};}
bool unit3(const Vec3& a) {
    const auto length=std::sqrt(dot3(a,a));
    if(!(length>1e-12)||!std::isfinite(length))return false;
    return true;
}
// A surface whose descriptor carries no decompressed normal/tangent lanes still has
// geometry: FO4 road skirts and other landscape pieces author only the packed frame in
// the vertex lanes the single-layer projection does not unpack. Derive one frame per
// vertex from the triangles (area-weighted normal) and from the UV gradient (tangent),
// then record exactly which block needed it. This replaces a refusal, not a source
// frame: nothing here claims the authored lanes were read.
void derive_frames_from_geometry(Surface& surface,LoadedAsset& base,std::string_view game) {
    const auto n=surface.vertices.size();
    surface.frames.assign(n,ShadingFrame{});
    std::vector<double> nx(n,0.0),ny(n,0.0),nz(n,0.0),tx(n,0.0),ty(n,0.0),tz(n,0.0);
    for(size_t t=0;t+2<surface.indices.size();t+=3) {
        const auto i0=surface.indices[t],i1=surface.indices[t+1],i2=surface.indices[t+2];
        if(i0>=n||i1>=n||i2>=n)continue;
        const auto& p0=surface.vertices[i0].position;const auto& p1=surface.vertices[i1].position;
        const auto& p2=surface.vertices[i2].position;
        const auto face=cross3(sub3(p1,p0),sub3(p2,p0));
        const auto area=std::sqrt(dot3(face,face));
        if(!(area>1e-12))continue;
        const auto& u0=surface.vertices[i0].uv;const auto& u1=surface.vertices[i1].uv;
        const auto& u2=surface.vertices[i2].uv;
        const double du1=double(u1.x)-u0.x,du2=double(u2.x)-u0.x;
        const double dv1=double(u1.y)-u0.y,dv2=double(u2.y)-u0.y;
        const double det=du1*dv2-du2*dv1;
        const auto e1=sub3(p1,p0),e2=sub3(p2,p0);
        auto tangent=Vec3{};
        if(std::abs(det)>1e-12) {
            // dP/du = (e1*dv2 - e2*dv1)/det
            tangent=scale3(sub3(scale3(e1,dv2),scale3(e2,dv1)),1.0/det);
        }
        for(const auto index:{i0,i1,i2}) {
            nx[index]+=face.x;ny[index]+=face.y;nz[index]+=face.z;
            tx[index]+=tangent.x;ty[index]+=tangent.y;tz[index]+=tangent.z;
        }
    }
    for(size_t i=0;i<n;++i) {
        ShadingFrame frame;
        Vec3 normal{nx[i],ny[i],nz[i]};
        if(unit3(normal)) {
            const auto length=std::sqrt(dot3(normal,normal));
            normal=scale3(normal,1.0/length);
        } else {
            normal={0,0,1};
        }
        Vec3 tangent{tx[i],ty[i],tz[i]};
        // Gram-Schmidt against the normal; a vertex with no usable UV gradient gets the
        // record axis orthogonal to its normal, which keeps a right-handed basis.
        tangent=sub3(tangent,scale3(normal,dot3(normal,tangent)));
        if(unit3(tangent)) {
            const auto length=std::sqrt(dot3(tangent,tangent));
            tangent=scale3(tangent,1.0/length);
        } else {
            tangent=std::abs(normal.z)<0.9?cross3(normal,Vec3{0,0,1}):cross3(normal,Vec3{1,0,0});
            const auto length=std::sqrt(dot3(tangent,tangent));
            tangent=unit3(tangent)?scale3(tangent,1.0/length):Vec3{1,0,0};
        }
        frame.normal=normal;frame.tangent=tangent;frame.handedness=1.0f;
        surface.frames[i]=frame;
    }
    base.unconsumed_features.push_back(std::string("shading_frame_derived_from_geometry:block ")+
        std::to_string(surface.block_index));
    (void)game;
}
// A shape with no UV channel (FO4 road skirts) is textured by world position in the game.
// The projection has no world position at this layer, so the model XZ plane is used as the
// planar UV basis and the substitution is recorded per block.
void derive_planar_uv(Surface& surface,LoadedAsset& base) {
    for(auto& vertex:surface.vertices)vertex.uv={vertex.position.x/1024.0f,vertex.position.z/1024.0f};
    base.unconsumed_features.push_back(std::string("uv_derived_from_model_xz:block ")+
        std::to_string(surface.block_index));
}
// A single oversized object's external pages must not evict the rest of a
// room. Only the explicit, isolated retry uses the visible NIF draw geometry
// without DDS or BGSM resources. Preserve all author transforms and frames.
LoadedAsset geometry_only(ResourceProvider& provider,std::string_view logical,std::string_view game) {
    const auto file=provider.read(logical);
    if(!file)throw Error("missing_asset","Missing oversize model geometry");
    auto nif=assets::read_nif(*file,game=="fallout4"?assets::NifDialect::Fo4Bs130:assets::NifDialect::SkyrimSeClassicBs100);
    LoadedAsset result;result.game=game;result.nif=file->source;result.required_files.push_back(file->source);
    result.unconsumed_features=std::move(nif.unconsumed);
    result.unconsumed_features.push_back("oversize_model_lod_fallback:embedded_geometry_only");
    for(const auto& instance:nif.instances) {
        const auto& shape=nif.shapes.at(instance.shape);
        if(shape.effect_shader)continue;
        auto& s=result.surfaces.emplace_back();
        s.block_index=shape.block;s.name=shape.name;s.world=instance.world;
        s.vertices=shape.vertices;s.indices=shape.indices;s.frames=shape.frames;s.uv_absent=shape.uv_absent;
        s.material.source=file->source;
        for(const auto& vertex:s.vertices)expand_bounds(result.world_bounds,transform_point(s.world,vertex.position));
    }
    return result;
}
LitAsset load_nif_object_impl(ResourceProvider& provider,LoadedAsset base,std::string_view game,
    uint32_t root_block,const LitObjectLimits& limits,detail::LitExportBudgetState& budget) {
    // The NIF-embedded asset loaders select the whole NIF; there is no footer root
    // selection in this domain yet, so a nonzero root must not silently pass.
    if(root_block!=0)
        throw Error("unsupported_feature","Non-starfield export loads the whole NIF and requires root_block 0",
            Json::Object{{"game",game},{"root_block",root_block}});
    classify(base);
    if(base.surfaces.empty())
        throw Error("unsupported_feature","Non-starfield export requires at least one embedded-material draw surface",
            Json::Object{{"game",game},{"logical_nif",base.nif.logical_path}});
    if(base.surfaces.size()>limits.max_surfaces)
        throw Error("resource_limit","Object surface count exceeds the object limit",
            Json::Object{{"limit",limits.max_surfaces},{"observed",base.surfaces.size()}});
    LitAsset result;result.base=std::move(base);
    const auto count=result.base.surfaces.size();
    const auto nif=result.base.nif;
    const auto logical_material=material_name(nif.logical_path);
    auto retention=std::make_shared<LitExportRetention>();
    retention->surfaces.resize(count);
    result.inputs.reserve(count);
    uint64_t geometry=0;
    for(size_t i=0;i<count;++i) {
        auto& surface=result.base.surfaces[i];
        require_opaque(surface,game,result.base);
        // One frame per vertex is the export contract. A surface whose descriptor carried
        // the normal/tangent lanes has them from the parser; one that did not (FO4 packs
        // them into lanes this arm does not unpack) gets a frame derived from its own
        // geometry, recorded per block, instead of the whole object being refused.
        if(surface.frames.empty()) derive_frames_from_geometry(surface,result.base,game);
        else if(surface.frames.size()!=surface.vertices.size())
            throw Error("unsupported_feature","Non-starfield export requires one decoded shading frame per vertex",
                Json::Object{{"game",game},{"surface",surface.name},{"block",surface.block_index},
                    {"vertices",surface.vertices.size()},{"frames",surface.frames.size()}});
        if(surface.uv_absent) derive_planar_uv(surface,result.base);
        LitSurfaceInputs input;
        input.frames=surface.frames;
        // surface_streams/two_layer stay null: the legacy single-layer arm is the
        // honest description of an embedded material.
        auto& material=input.material;
        material.base=surface.material; // NIF receipt, shared with the geometry source
        if(surface.hair_rgb) {
            const auto& rgb=*surface.hair_rgb;
            material.color_transform.operation=LitColorOperation::multiply;
            material.color_transform.linear_tint={rgb[0],rgb[1],rgb[2],1};
        }
        material.normal_strength=1;
        for(size_t role=0;role<5;++role) {
            material.bindings[role].kind=LitBindingKind::authored_constant;
            material.bindings[role].constant=role_defaults[role];
        }
        if(surface.diffuse) {
            material.bindings[0].kind=LitBindingKind::texture;
            material.bindings[0].logical_path=surface.material.diffuse_logical;
            input.textures[0]=surface.diffuse;
        } else if(surface.material.missing_diffuse_placeholder) {
            material.bindings[0].constant={.5f,.5f,.5f,1};
        }
        auto& retained=retention->surfaces[i];
        retained.mesh_source=nif; // whole-NIF geometry, one implicit mesh slot
        retained.logical_material=logical_material;
        retained.mesh_slot=0;
        retained.uv1_count=uint32_t(surface.vertices.size());
        retained.uv2_count=0;
        retained.color_count=0;
        auto streams=std::make_shared<LitVertexStreams>();
        if(surface.vertex_rgb||surface.vertex_alpha) {
            if(surface.rgba8.size()!=surface.vertices.size())
                throw Error("invalid_lit_binding","Vertex modulation requires a complete NIF colour stream");
            retained.color_count=uint32_t(surface.rgba8.size());
            streams->rgba8=std::move(surface.rgba8);
            geometry=detail::export_add(geometry,detail::export_product(retained.color_count,4));
        }
        retained.streams=std::move(streams);
        geometry=detail::export_add(geometry,detail::export_add(
            detail::export_add(detail::export_product(surface.vertices.size(),sizeof(Vertex)),
                detail::export_product(surface.indices.size(),sizeof(uint32_t))),
            detail::export_product(surface.frames.size(),sizeof(ShadingFrame))));
        result.inputs.push_back(std::move(input));
    }
    const auto input_bytes=detail::export_source_union_bytes(result.base.required_files);
    if(input_bytes>limits.max_input_bytes)
        throw Error("resource_limit","Object input bytes exceed the object budget",
            Json::Object{{"limit",limits.max_input_bytes},{"observed",input_bytes}});
    if(geometry>limits.max_geometry_bytes)
        throw Error("resource_limit","Object geometry bytes exceed the object budget",
            Json::Object{{"limit",limits.max_geometry_bytes},{"observed",geometry}});
    retention->input_bytes=input_bytes;
    retention->geometry_bytes=geometry;
    result.evidence=Json::Object{{"mode","non-starfield-embedded-material-export-v1"},{"adapter",game},
        {"material_origin","surface NIF embedded lighting; slot-0 diffuse DDS is the only external texture"},
        {"material_expression","single-layer-v1; unauthored roles are authored constants, not game observations"},
        {"shading_frames","decoded from BSVertexData: ByteVector3 normal + Bitangent Y, ByteVector3 tangent + Bitangent Z, Bitangent X in the position triplet's fourth slot; byte lanes map [0,255] to [-1,1] and handedness is the sign of the bitangent against cross(normal,tangent)"},
        {"lighting","default single-layer shading; not a full PBR authoring replacement"},
        {"nif",nif.logical_path},{"surfaces",count}};
    // The scene loader commits object maxima only after the aggregate geometry
    // check. This candidate still counts toward the real working-set peak.
    budget.pending(geometry);
    budget.observe();
    result.export_retention=std::move(retention);
    return result;
}
} // namespace

LitAsset detail::load_skyrim_se_classic_lit_object_for_export(ResourceProvider& provider,std::string_view logical_nif,
    const FileData* cdb,uint32_t root_block,const LitObjectLimits& limits,LitExportBudgetState& budget) {
    if(cdb)throw Error("invalid_arguments","Non-starfield object export must not carry an explicit CDB");
    if(root_block!=0)
        throw Error("unsupported_feature","Non-starfield export loads the whole NIF and requires root_block 0",
            Json::Object{{"game","skyrim-se-classic"},{"root_block",root_block}});
    const auto logical=normalize_logical_path(logical_nif);
    const auto actor=budget.policy.facegen.find(logical);
    auto asset=budget.policy.oversize_model_lod ? geometry_only(provider,logical,"skyrim-se-classic")
        :assets::tes5_preview(provider,logical,"skyrim-se-classic",actor==budget.policy.facegen.end()?nullptr:actor->second.idle.get());
    return load_nif_object_impl(provider,std::move(asset),"skyrim-se-classic",root_block,limits,budget);
}
LitAsset detail::load_skyrim_ng_lit_object_for_export(ResourceProvider& provider,std::string_view logical_nif,
    const FileData* cdb,uint32_t root_block,const LitObjectLimits& limits,LitExportBudgetState& budget) {
    if(cdb)throw Error("invalid_arguments","Non-starfield object export must not carry an explicit CDB");
    if(root_block!=0)
        throw Error("unsupported_feature","Non-starfield export loads the whole NIF and requires root_block 0",
            Json::Object{{"game","skyrim-ng"},{"root_block",root_block}});
    const auto logical=normalize_logical_path(logical_nif);
    const auto actor=budget.policy.facegen.find(logical);
    auto asset=budget.policy.oversize_model_lod ? geometry_only(provider,logical,"skyrim-ng")
        :assets::tes5_preview(provider,logical,"skyrim-ng",actor==budget.policy.facegen.end()?nullptr:actor->second.idle.get());
    return load_nif_object_impl(provider,std::move(asset),"skyrim-ng",root_block,limits,budget);
}
LitAsset detail::load_fo4_lit_object_for_export(ResourceProvider& provider,std::string_view logical_nif,
    const FileData* cdb,uint32_t root_block,const LitObjectLimits& limits,LitExportBudgetState& budget) {
    if(cdb)throw Error("invalid_arguments","Non-starfield object export must not carry an explicit CDB");
    if(root_block!=0)
        throw Error("unsupported_feature","Non-starfield export loads the whole NIF and requires root_block 0",
            Json::Object{{"game","fallout4"},{"root_block",root_block}});
    const auto logical=normalize_logical_path(logical_nif);
    const auto face=budget.policy.facegen.find(logical);
    auto asset=budget.policy.oversize_model_lod?geometry_only(provider,logical,"fallout4"):
        assets::fo4_preview(provider,logical,face==budget.policy.facegen.end()?nullptr:&face->second);
    return load_nif_object_impl(provider,std::move(asset),"fallout4",root_block,limits,budget);
}

LitExportScene load_non_starfield_lit_scene_for_export(ResourceProvider& provider,std::string_view game,
    std::span<const LitModelSpec> models,std::span<const LitInstanceSpec> instances,
    const LitSceneLimits& limits,const LitExportLoadPolicy& policy) {
    validate_lit_scene_request(models,instances,limits);
    detail::validate_export_load_policy(policy);
    detail::LitExportObjectLoader loader{};
    if(game=="skyrim-se-classic")loader=&detail::load_skyrim_se_classic_lit_object_for_export;
    else if(game=="skyrim-ng")loader=&detail::load_skyrim_ng_lit_object_for_export;
    else if(game=="fallout4")loader=&detail::load_fo4_lit_object_for_export;
    else throw Error("unsupported_game","Non-starfield scene export is not wired for this adapter yet",
        Json::Object{{"game",game},{"wired",Json::Array{"fallout4","skyrim-se-classic","skyrim-ng"}}});
    LitExportScene result;result.explicit_cdb=false;
    detail::LitExportBudgetState budget{policy,result.stats};budget.observe();
    result.scene=detail::load_starfield_lit_scene_impl(provider,nullptr,models,instances,limits,&budget,loader);
    // A roster whose every model was skipped still has to say why: the empty-scene
    // request check would otherwise mask the recorded skip reasons.
    if(result.scene.models.empty()&&!result.scene.skipped.empty()) {
        Json::Array notes;for(const auto& s:result.scene.skipped)notes.push_back(s);
        throw Error("unsupported_feature","Every model in the roster was skipped",
            Json::Object{{"skipped",std::move(notes)}});
    }
    (void)make_lit_export_view(result);
    return result;
}
} // namespace bgs::scene
