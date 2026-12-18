#include "bgs_scene/lit_export_view.hpp"
#include "../assets/lit_assembly_internal.hpp"
#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <tuple>

namespace bgs::scene {
namespace {
void admit(bool ok,std::string_view message) {
    if(!ok)throw Error("invalid_lit_binding",std::string(message));
}
bool same_source(const SourceFile& a,const SourceFile& b) {
    return a.logical_path==b.logical_path&&a.physical_path==b.physical_path&&a.size==b.size&&a.sha256==b.sha256;
}
void source(const SourceFile& s) {
    admit(!s.logical_path.empty()&&!s.physical_path.empty()&&s.sha256.size()==64,"Export requires an actual source receipt");
    admit(normalize_logical_path(s.logical_path)==s.logical_path,"Export source logical path must already be normalized");
    for(const char c:s.sha256)admit((c>='0'&&c<='9')||(c>='a'&&c<='f'),"Export source digest must be lowercase SHA256");
}
bool contains_source(const std::vector<SourceFile>& files,const SourceFile& s) {
    for(const auto& f:files)if(same_source(f,s))return true;
    return false;
}
uint64_t source_bytes(const std::vector<SourceFile>& files) {
    std::set<std::tuple<std::filesystem::path,std::string,uint64_t>> seen;
    uint64_t n=0;
    for(const auto& f:files) {
        source(f);
        if(seen.emplace(f.physical_path,f.sha256,f.size).second)n=detail::export_add(n,f.size);
    }
    return n;
}
void finite(float f) {admit(std::isfinite(f),"Export source contains a nonfinite float");}
void unit(float f) {admit(std::isfinite(f)&&f>=0&&f<=1,"Export material value outside [0,1]");}
void export_transform(const LitColorTransform& t) {
    admit(uint32_t(t.operation)<=2,"Unknown export color operation");
    for(float f:t.linear_tint)unit(f);
}
void export_channels(const std::array<LitBinding,5>& bindings,
                     const std::array<std::shared_ptr<const DdsTexture>,5>& textures) {
    for(size_t role=0;role<bindings.size();++role) {
        const auto& b=bindings[role];const auto& t=textures[role];
        for(float f:b.constant)finite(f);
        if(b.kind==LitBindingKind::texture) {
            admit(t&&t->file&&t->file->source.logical_path==b.logical_path&&
                b.logical_path.starts_with("textures/")&&b.logical_path.ends_with(".dds")&&
                normalize_logical_path(b.logical_path)==b.logical_path,"Export texture binding has invalid identity");
            // The real DDS reader certifies the payload interval and EOF before
            // the binding is assembled. The package writer rechecks that proof.
            const auto format=t->format;
            const bool color=format==TextureFormat::Bc1||format==TextureFormat::Bc2||format==TextureFormat::Bc3||
                format==TextureFormat::Bc6h||format==TextureFormat::Bc7||format==TextureFormat::Rgba8;
            admit(role==0?color:role==1?format==TextureFormat::Bc5Snorm:format==TextureFormat::Bc4Unorm,
                "Export DDS qualifier/format mismatch");
        } else {
            admit(!t&&b.logical_path.empty()&&(b.kind==LitBindingKind::authored_constant||
                (role!=0&&b.kind==LitBindingKind::reference_default)),"Invalid export fileless material binding");
            if(role==0)for(float f:b.constant)unit(f);
            else if(role==1)for(size_t k=0;k<3;++k)admit(b.constant[k]>=-1&&b.constant[k]<=1,"Export normal constant is not signed");
            else unit(b.constant[0]);
        }
    }
}
void export_mask(const ScalarMaskInputs& mask,ScalarMaskPurpose purpose) {
    const auto& p=mask.projection;
    admit(p.purpose==purpose,"Export scalar mask purpose mismatch");unit(p.linear_r);
    if(p.kind==ScalarMaskKind::texture)
        admit(mask.texture&&mask.texture->file&&mask.texture->format==TextureFormat::Bc4Unorm&&
            mask.texture->file->source.logical_path==p.logical_path&&p.logical_path.starts_with("textures/")&&
            p.logical_path.ends_with(".dds")&&normalize_logical_path(p.logical_path)==p.logical_path,"Invalid export scalar mask texture");
    else admit(!mask.texture&&p.logical_path.empty()&&(p.kind==ScalarMaskKind::authored_constant||
        (p.kind==ScalarMaskKind::reference_one&&p.linear_r==1)),"Invalid export fileless scalar mask");
}
void uv_values(Vec2 uv,Vec2 scale,Vec2 offset) {
    for(float f:{uv.x,uv.y,scale.x,scale.y,offset.x,offset.y})finite(f);
    // Check each binary32 stage, not a double expression which could conceal
    // an overflowing multiply followed by cancellation at the addition.
    const float x=uv.x*scale.x,y=uv.y*scale.y;finite(x);finite(y);
    finite(x+offset.x);finite(y+offset.y);
}
void uv_owner(const PbrUvProjection& p,const Surface& surface,const LitExportSurfaceRetention& retained) {
    admit(p.source_channel<=3&&p.coordinates==(p.source_channel>1?PbrUvSet::second:PbrUvSet::first),
        "Export UV owner source channel disagrees with effective coordinates");
    admit(p.address==PbrAddressMode::wrap||p.address==PbrAddressMode::clamp,"Export UV owner has unknown address mode");
    if(p.coordinates==PbrUvSet::second)admit(retained.uv2_count==surface.vertices.size(),"Export UV owner selects missing UV2");
    for(size_t i=0;i<surface.vertices.size();++i)
        uv_values(p.coordinates==PbrUvSet::second?retained.streams->uv2[i]:surface.vertices[i].uv,p.scale,p.offset);
}
uint64_t validate_surface(const Surface& s,const LitSurfaceInputs& in,const LitExportSurfaceRetention& r,
    bool explicit_cdb) {
    lit_assembly::validate_surface_input_arm(in); // original exclusive arm, unchanged
    admit((s.material.root_template=="reference-opaque-two-layer-v1")==bool(in.two_layer),"Export raster template/input arm mismatch");
    const auto n=s.vertices.size();
    admit(n&&n<=INT32_MAX&&!s.indices.empty()&&s.indices.size()<=INT32_MAX&&s.indices.size()%3==0&&in.frames.size()==n,
        "Export requires complete int32-domain source geometry and one shading frame per vertex");
    admit(r.mesh_slot==0&&r.streams&&r.uv1_count==n,"Export surface retention/slot/UV1 count is missing or inconsistent");
    source(r.mesh_source);
    if(explicit_cdb)
        admit(r.mesh_source.logical_path.starts_with("geometries/")&&r.mesh_source.logical_path.ends_with(".mesh"),"Export surface receipt must identify its source mesh");
    else
        // Without an external mesh the surface geometry keeps its own NIF
        // identity; make_lit_export_view enforces the exact same-source match.
        admit(r.mesh_source.logical_path.starts_with("meshes/")&&r.mesh_source.logical_path.ends_with(".nif"),
            "Export surface receipt must identify its own source NIF");
    admit(normalize_logical_path(r.logical_material)==r.logical_material&&r.logical_material.starts_with("materials/")&&r.logical_material.ends_with(".mat"),
        "Export surface requires its normalized logical material");
    const auto& streams=*r.streams;
    admit(r.color_count==streams.rgba8.size()&&r.uv2_count==streams.uv2.size()&&
        (!r.color_count||r.color_count==n)&&(!r.uv2_count||r.uv2_count==n),"Export source streams have partial/mismatched raw counts");
    for(const auto& v:s.vertices)for(float f:{v.position.x,v.position.y,v.position.z,v.uv.x,v.uv.y})finite(f);
    for(const auto uv:streams.uv2){finite(uv.x);finite(uv.y);}
    for(const auto& frame:in.frames) {
        for(float f:{frame.normal.x,frame.normal.y,frame.normal.z,frame.tangent.x,frame.tangent.y,frame.tangent.z})finite(f);
        const auto a=frame.normal,b=frame.tangent;
        admit((a.x!=0||a.y!=0||a.z!=0)&&(b.x!=0||b.y!=0||b.z!=0)&&
            (frame.handedness==1||frame.handedness==-1),"Export source frame is zero or has an invalid sign");
        const double x=double(a.y)*b.z-double(a.z)*b.y,y=double(a.z)*b.x-double(a.x)*b.z,z=double(a.x)*b.y-double(a.y)*b.x;
        admit(x!=0||y!=0||z!=0,"Export source normal and tangent are collinear");
    }
    for(uint32_t index:s.indices)admit(index<n&&index<=INT32_MAX,"Export source index outside int32/vertex domain");
    if(in.two_layer) {
        admit(in.surface_streams==r.streams,"Export two-layer streams must share the actual input owner");
        const auto& two=*in.two_layer;
        if(two.blender.use_vertex_mask)admit(r.color_count==n,"Export vertex mask requires actual RGBA, not a default COLOR");
        for(const auto& layer:two.layers) {
            uv_owner(layer.projection.uv,s,r);
            if(explicit_cdb) {
                unit(layer.projection.normal_strength);export_transform(layer.projection.color_transform);
                export_channels(layer.projection.bindings,layer.textures);
            }
        }
        if(const auto& third=two.third_layer) {
            admit(explicit_cdb,"Third-layer preview requires Starfield sources");
            const auto& b=third->blender;
            if(b.use_vertex_mask)admit(r.color_count==n,"Third-layer mask requires authored RGBA");
            unit(b.position);unit(b.effective_contrast_uniform);unit(b.mask_intensity);
            admit(uint32_t(b.vertex_channel)<=3&&uint32_t(b.normal_mode)<=1,"Unknown third-layer blender control");
            uv_owner(third->mask.projection.uv,s,r);export_mask(third->mask,ScalarMaskPurpose::blender);
            const auto& layer=third->layer;
            uv_owner(layer.projection.uv,s,r);unit(layer.projection.normal_strength);
            export_transform(layer.projection.color_transform);export_channels(layer.projection.bindings,layer.textures);
        }
        // Disabled owners still carry declared source semantics.
        uv_owner(two.blender_mask.projection.uv,s,r);uv_owner(two.detail_mask.projection.uv,s,r);
        if(explicit_cdb) {
            const auto& b=two.blender;
            unit(b.position);unit(b.effective_contrast_uniform);unit(b.mask_intensity);
            admit(uint32_t(b.vertex_channel)<=3&&uint32_t(b.normal_mode)<=1,"Unknown export blender channel/mode");
            export_mask(two.blender_mask,ScalarMaskPurpose::blender);export_mask(two.detail_mask,ScalarMaskPurpose::global_detail);
        }
    } else {
        for(const auto& v:s.vertices)uv_values(v.uv,in.material.base.uv_scale,in.material.base.uv_offset);
        if(explicit_cdb) {
            unit(in.material.normal_strength);export_transform(in.material.color_transform);
            export_channels(in.material.bindings,in.textures);
            if(const auto& decal=in.material.decal) {
                admit(s.material.preview_alpha_blend&&s.material.alpha==decal->overall_alpha&&
                      (decal->normal_only()||(decal->write_mask&7u)==7u),"Invalid decal raster or mask");
                if(!decal->opacity_path.empty()) {
                    ScalarMaskInputs mask;
                    mask.projection.purpose=ScalarMaskPurpose::decal_opacity;
                    mask.projection.kind=ScalarMaskKind::texture;
                    mask.projection.logical_path=decal->opacity_path;
                    mask.texture=in.decal_opacity;
                    export_mask(mask,ScalarMaskPurpose::decal_opacity);
                }
            }
            admit(!in.decal_opacity||(in.material.decal&&!in.material.decal->opacity_path.empty()),
                  "Unbound decal opacity texture");
            admit(same_source(in.material.base.source,s.material.source),"Export single-layer material source mismatch");
        }
    }
    if(explicit_cdb) {
        finite(s.material.alpha);
        const auto& m=s.material;
        admit(m.z_test&&!m.tes5_specular&&(m.preview_alpha_blend?
            !in.two_layer&&m.alpha_blend&&!m.alpha_test&&!m.z_write&&m.alpha>=0&&m.alpha<=1:m.z_write),
            "Starfield raster outside export domain");
    }
    auto bytes=detail::export_add(detail::export_product(n,20),detail::export_product(in.frames.size(),28));
    bytes=detail::export_add(bytes,detail::export_product(s.indices.size(),4));
    bytes=detail::export_add(bytes,detail::export_product(r.color_count,4));
    return detail::export_add(bytes,detail::export_product(r.uv2_count,8));
}
} // namespace

static LitExportScene load_export(ResourceProvider& provider,const FileData& cdb,
    std::span<const LitModelSpec> models,std::span<const LitInstanceSpec> instances,
    const LitSceneLimits& limits,const LitExportLoadPolicy& policy,std::optional<uint32_t> member) {
    validate_lit_scene_request(models,instances,limits);
    detail::validate_export_load_policy(policy);
    LitExportScene result;result.cdb_source=cdb.source;result.explicit_cdb=true;
    if(member&&(models.size()!=1||instances.size()!=1||instances.front().transform.m!=identity_matrix().m||*member==UINT32_MAX))
        throw Error("invalid_arguments","Member export requires one model and one identity preview placement");
    detail::LitExportBudgetState budget{policy,result.stats};budget.member_block=member;
    budget.admit_surface=validate_surface;
    budget.observe();
    result.scene=detail::load_starfield_lit_scene_impl(provider,&cdb,models,instances,limits,
        &budget,detail::load_starfield_lit_object_for_export);
    // A roster whose every model was skipped still has to say why: the empty-scene request
    // check below would otherwise report "lists must both be nonempty", which hides the
    // recorded skip reasons (same guard the non-starfield loader applies).
    if(result.scene.models.empty()&&!result.scene.skipped.empty()) {
        Json::Array notes;for(const auto& s:result.scene.skipped)notes.push_back(s);
        throw Error("unsupported_feature","Every model in the roster was skipped",
            Json::Object{{"skipped",std::move(notes)}});
    }
    // Same eligibility checks for a fresh loader result and hand-built owners.
    // The temporary borrowed view does not escape a subsequent result move.
    (void)make_lit_export_view(result);
    return result;
}

LitExportScene load_starfield_lit_scene_for_export(ResourceProvider& provider,const FileData& cdb,
    std::span<const LitModelSpec> models,std::span<const LitInstanceSpec> instances,
    const LitSceneLimits& limits,const LitExportLoadPolicy& policy) {
    return load_export(provider,cdb,models,instances,limits,policy,std::nullopt);
}
LitExportScene load_starfield_lit_member_scene_for_export(ResourceProvider& provider,const FileData& cdb,
    std::span<const LitModelSpec> models,std::span<const LitInstanceSpec> instances,
    const LitSceneLimits& limits,const LitExportLoadPolicy& policy,uint32_t block) {
    return load_export(provider,cdb,models,instances,limits,policy,block);
}

LitExportView make_lit_export_view(const LitExportScene& owner) {
    const auto& scene=owner.scene;LitExportView view{&owner,{},{},{}};
    view.draws=lit_scene_draw_views(scene); // graph coverage + affine root-once worlds
    // The domain flag and the receipt must agree: an explicit CDB is indissolubly
    // tied to the starfield adapter, every other adapter has no CDB at all.
    admit(owner.explicit_cdb==!owner.cdb_source.logical_path.empty(),
        "Export scene CDB domain flag disagrees with its material-source receipt");
    if(owner.explicit_cdb) {
        source(owner.cdb_source);
        admit(contains_source(scene.required_files,owner.cdb_source),"Export scene lacks its explicit CDB receipt");
    }
    const auto input_bytes=source_bytes(scene.required_files);
    admit(input_bytes==scene.unique_input_bytes,"Export scene input bytes disagree with actual source union");
    std::map<const LitAsset*,uint32_t> seen;uint64_t geometry=0,max_input=0,max_geometry=0,max_source=0;
    for(const auto& f:scene.required_files)max_source=std::max(max_source,f.size);
    for(size_t model_index=0;model_index<scene.models.size();++model_index) {
        const auto& model=scene.models[model_index];const auto& asset=*model.asset;
        auto found=seen.find(&asset);
        if(found!=seen.end()){view.model_asset_indices.push_back(found->second);continue;}
        const auto index=static_cast<uint32_t>(view.assets.size());seen.emplace(&asset,index);view.model_asset_indices.push_back(index);
        try {
            admit(asset.export_retention&&asset.export_retention->surfaces.size()==asset.base.surfaces.size(),"Export asset has no complete same-parse retention");
            admit(asset.base.surfaces.size()<=scene.limits.object_limits.max_surfaces,"Export asset surface count exceeds object limit");
            const auto& retained=*asset.export_retention;
            admit(owner.explicit_cdb==(asset.base.game=="starfield"),
                "Export asset adapter domain disagrees with its scene");
            admit(contains_source(asset.base.required_files,asset.base.nif)&&
                (!owner.explicit_cdb||contains_source(asset.base.required_files,owner.cdb_source)),
                "Export asset NIF/CDB receipts are incomplete");
            for(const auto& f:asset.base.required_files)admit(contains_source(scene.required_files,f),"Export asset source is absent from scene union");
            const auto bytes=source_bytes(asset.base.required_files);
            admit(retained.input_bytes==bytes,"Export object input byte count disagrees with source receipts");
            LitExportAssetView av{&asset,{}};uint64_t asset_geometry=0;
            for(size_t i=0;i<asset.base.surfaces.size();++i)try {
                const auto& s=asset.base.surfaces[i];const auto& in=asset.inputs[i];const auto& r=retained.surfaces[i];
                admit(contains_source(asset.base.required_files,r.mesh_source),"Export mesh receipt absent from asset sources");
                // Single material origin per domain: the explicit CDB on starfield,
                // the surface's own NIF otherwise. Fallout 4 is the one native adapter
                // whose material is a separate local BGSM resolved beside the NIF: that
                // file is part of this asset's own required sources, so it stays a local
                // origin and never becomes a foreign/CDB material.
                if(owner.explicit_cdb)
                    if(r.logical_material==starfield_unnamed_preview_material) {
                        admit(same_source(s.material.source,asset.base.nif)&&!in.two_layer&&
                            in.material.bindings[0].kind==LitBindingKind::authored_constant&&
                            std::none_of(in.textures.begin(),in.textures.end(),[](const auto& t){return bool(t);}),
                            "Unnamed material preview must be fileless and originate in its own NIF");
                    } else admit(same_source(s.material.source,owner.cdb_source),"Export surface material source is not its explicit CDB");
                else
                    admit(same_source(r.mesh_source,asset.base.nif)&&
                        (same_source(s.material.source,asset.base.nif)||
                         contains_source(asset.base.required_files,s.material.source)),
                        "Export surface material source is neither its NIF nor a resolved local material");
                asset_geometry=detail::export_add(asset_geometry,validate_surface(s,in,r,owner.explicit_cdb));
                av.surfaces.push_back({&s,&in,&r});
            }catch(const Error& e) {
                throw Error(e.code(),e.what(),Json::Object{{"source_surface_index",i},{"cause",e.context()}});
            }
            admit(asset_geometry==retained.geometry_bytes,"Export object geometry bytes disagree with actual streams");
            if(bytes>scene.limits.object_limits.max_input_bytes||asset_geometry>scene.limits.object_limits.max_geometry_bytes)
                throw Error("resource_limit","Export asset exceeds effective object byte budget");
            geometry=detail::export_add(geometry,asset_geometry);max_input=std::max(max_input,bytes);max_geometry=std::max(max_geometry,asset_geometry);
            view.assets.push_back(std::move(av));
        }catch(const Error& e) {
            throw Error(e.code(),e.what(),Json::Object{{"model_index",model_index},{"model_id",model.spec.id},{"cause",e.context()}});
        }
    }
    admit(geometry==scene.unique_geometry_bytes,"Export scene geometry bytes disagree with complete shared asset roster");
    if(geometry>scene.limits.max_unique_geometry_bytes||input_bytes>scene.limits.max_unique_input_bytes)
        throw Error("resource_limit","Export scene exceeds effective unique byte budget");
    admit(owner.stats.max_object_input_bytes==max_input&&owner.stats.max_object_geometry_bytes==max_geometry&&
        owner.stats.max_source_file_bytes==max_source,"Export load statistics disagree with retained typed source counters");
    return view;
}
} // namespace bgs::scene
