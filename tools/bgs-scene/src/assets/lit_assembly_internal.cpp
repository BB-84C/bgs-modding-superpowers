#include "lit_assembly_internal.hpp"
#include "detail.hpp"

namespace bgs::scene::lit_assembly {
void charge(uint64_t& used,uint64_t count,uint64_t limit,std::string_view message) {
    if(used>limit||count>limit-used)throw Error("resource_limit",std::string(message));
    used+=count;
}
namespace {
uint64_t product(uint64_t count,uint64_t stride) {
    if(stride&&count>std::numeric_limits<uint64_t>::max()/stride)
        throw Error("resource_limit","Lit geometry payload multiplication overflow");
    return count*stride;
}
}
uint64_t geometry_bytes(uint64_t vertices,uint64_t frames,uint64_t indices) {
    uint64_t bytes=0;const auto limit=std::numeric_limits<uint64_t>::max();
    charge(bytes,product(vertices,sizeof(Vertex)),limit,"Lit vertex payload overflow");
    charge(bytes,product(frames,sizeof(ShadingFrame)),limit,"Lit frame payload overflow");
    charge(bytes,product(indices,sizeof(uint32_t)),limit,"Lit index payload overflow");return bytes;
}
uint64_t surface_stream_bytes(const LitVertexStreams& streams) {
    uint64_t bytes=product(streams.rgba8.size(),4);
    charge(bytes,product(streams.uv2.size(),8),std::numeric_limits<uint64_t>::max(),"Surface stream payload overflow");
    return bytes;
}
namespace {
void admit(bool condition,std::string_view message) {
    if(!condition)throw Error("invalid_lit_binding",std::string(message));
}
void unit(float value) {admit(std::isfinite(value)&&value>=0&&value<=1,"Nonfinite or out-of-domain two-layer parameter");}
void validate_uv(const PbrUvProjection& uv) {
    admit(uv.source_channel<=3,"Unknown source UV channel");
    admit(uv.coordinates==(uv.source_channel>1?PbrUvSet::second:PbrUvSet::first),"Source channel/effective UV set disagree");
    admit(uv.address==PbrAddressMode::wrap||uv.address==PbrAddressMode::clamp,"Unsupported UV address mode");
    for(float f:{uv.scale.x,uv.scale.y,uv.offset.x,uv.offset.y})admit(std::isfinite(f),"Nonfinite two-layer UV projection");
}
void validate_uv_stream(const PbrUvProjection& uv,const StarfieldShadingMesh& mesh) {
    validate_uv(uv);
    if(uv.coordinates==PbrUvSet::second)admit(mesh.surface_streams.uv2.size()==mesh.mesh.vertices.size(),"Used UV2 stream must cover every source vertex");
    const double limit=std::numeric_limits<float>::max();
    for(size_t i=0;i<mesh.mesh.vertices.size();++i) {
        const auto p=uv.coordinates==PbrUvSet::second?mesh.surface_streams.uv2[i]:mesh.mesh.vertices[i].uv;
        const double x=double(p.x)*uv.scale.x,y=double(p.y)*uv.scale.y;
        for(double f:{double(p.x),double(p.y),x,y,x+uv.offset.x,y+uv.offset.y})
            admit(std::isfinite(f)&&std::abs(f)<=limit,"Used UV arithmetic exceeds finite binary32 domain");
    }
}
void texture_path(std::string_view path) {
    const auto logical=normalize_logical_path(path);
    admit(logical.starts_with("textures/")&&logical.ends_with(".dds"),"Texture must name a textures/... DDS");
}
void validate_channel(const LitBinding& channel,size_t role) {
    admit(channel.kind==LitBindingKind::texture||channel.kind==LitBindingKind::authored_constant||channel.kind==LitBindingKind::reference_default,"Unknown PBR binding kind");
    for(float f:channel.constant)admit(std::isfinite(f),"Nonfinite shader-domain binding value");
    if(channel.kind==LitBindingKind::texture) {texture_path(channel.logical_path);return;}
    admit(channel.logical_path.empty(),"Fileless binding must not name a file");
    if(role==0)admit(channel.kind==LitBindingKind::authored_constant,"Layer color cannot fall back to a reference black texture");
    if(role==1)for(size_t i=0;i<3;++i)admit(channel.constant[i]>=-1&&channel.constant[i]<=1,"Normal constant must already be signed");
    else unit(channel.constant[0]);
    if(role==0)for(float f:channel.constant)unit(f);
}
void validate_mask(const ScalarMaskProjection& p) {
    admit(p.purpose==ScalarMaskPurpose::blender||p.purpose==ScalarMaskPurpose::global_detail||
          p.purpose==ScalarMaskPurpose::decal_opacity,"Unknown mask purpose");
    admit(p.kind==ScalarMaskKind::texture||p.kind==ScalarMaskKind::authored_constant||p.kind==ScalarMaskKind::reference_one,"Unknown mask binding kind");
    unit(p.linear_r);validate_uv(p.uv);
    if(p.kind==ScalarMaskKind::texture)texture_path(p.logical_path);
    else {
        admit(p.logical_path.empty(),"Fileless mask must not name a file");
        if(p.kind==ScalarMaskKind::reference_one)admit(p.linear_r==1,"Reference-one mask must remain one");
    }
}
std::shared_ptr<const DdsTexture> bind_channel(Resources& resources,LitBinding& channel,size_t role) {
    if(channel.kind!=LitBindingKind::texture) {
        channel.evidence["binding_verified"]=true;channel.evidence["file_loaded"]=false;return {};
    }
    const auto key=std::make_pair(normalize_logical_path(channel.logical_path),LitRole(role));
    auto found=resources.textures.find(key);
    if(found==resources.textures.end()) {
        std::shared_ptr<const FileData> file;
        try {file=resources.required(key.first);}
        catch(const Error& e) {
            // Preview only. Keep the strict inspector and required normals
            // unchanged; a missing colour projects as neutral, not a file.
            if(!resources.texture_degradations||e.code()!="missing_asset"||role==1||role>4)throw;
            if(role==0) {
                resources.texture_degradations->push_back("missing_diffuse_placeholder:"+key.first);
                channel.kind=LitBindingKind::authored_constant;channel.constant={.5f,.5f,.5f,1};
                channel.logical_path.clear();
                channel.evidence=Json::Object{{"binding_verified",true},{"file_loaded",false},
                    {"degradation","missing_diffuse_placeholder"},{"missing_dependency",key.first}};
                return {};
            }
            resources.texture_degradations->push_back("optional_texture_missing:"+
                std::string(role_names[role])+":"+key.first);
            channel.kind=LitBindingKind::reference_default;
            channel.logical_path.clear();channel.constant={role==4?1.f:0.f,0,0,1};
            channel.evidence=Json::Object{{"binding_verified",true},{"file_loaded",false},
                {"degradation","reference_scalar"},{"missing_dependency",key.first}};
            return {};
        }
        try {
            auto decoded=read_lit_dds(*file,key.second);decoded.file=file;
            found=resources.textures.emplace(key,std::make_shared<const DdsTexture>(std::move(decoded))).first;
            ++resources.dds_decodes;
        }catch(const Error& e) {
            if(!resources.texture_degradations||e.code()!="unsupported_format"||
                std::string_view(e.what())!="DDS format does not match the lit channel role")
                throw Error(e.code(),e.what(),Json::Object{{"required_dependency",key.first},{"role",role_names[role]},{"cause",e.context()}});
            const auto rgb=channel.preview_base_color.value_or(std::array{.7f,.7f,.7f});
            const char* policy=role==0?(channel.preview_base_color?"authored_cdb_rgb":"neutral_light_gray"):
                role==1?"unbind_normal":"reference_scalar";
            resources.texture_degradations->push_back("texture_role_format_degraded:block "+
                std::to_string(resources.texture_geometry_block)+":"+std::string(role_names[role])+":"+key.first+":"+policy+":"+e.context().dump());
            channel.kind=role==0?LitBindingKind::authored_constant:LitBindingKind::reference_default;
            channel.logical_path.clear();channel.constant=role==0?std::array<float,4>{rgb[0],rgb[1],rgb[2],1}:
                role==1?std::array<float,4>{0,0,1,1}:std::array<float,4>{role==4?1.f:0.f,0,0,1};
            channel.evidence=Json::Object{{"binding_verified",true},{"file_loaded",false},
                {"degradation",policy},{"source",assets::source_json(file->source)},{"cause",e.context()}};
            return {};
        }
    }
    channel.evidence["binding_verified"]=true;channel.evidence["file_loaded"]=true;
    channel.evidence["bound_source"]=assets::source_json(found->second->file->source);
    channel.evidence["binding_authority"]="actual role-qualified DDS load; no failure fallback to replacement or default";
    return found->second;
}
}
std::shared_ptr<const DdsTexture> bind_scalar_mask(Resources& resources,ScalarMaskProjection& projection) {
    validate_mask(projection);
    projection.evidence["purpose"]=uint32_t(projection.purpose);
    if(projection.kind!=ScalarMaskKind::texture) {
        projection.evidence["binding_verified"]=true;projection.evidence["file_loaded"]=false;return {};
    }
    const auto key=std::make_pair(normalize_logical_path(projection.logical_path),projection.purpose);
    auto found=resources.mask_textures.find(key);
    if(found==resources.mask_textures.end()) {
        const auto actual=resources.required(key.first);
        try {
            auto decoded=read_scalar_mask_dds(actual,projection.purpose);
            admit(decoded.file.get()==actual.get(),"Mask decoder must retain the actual immutable FileData");
            found=resources.mask_textures.emplace(key,std::make_shared<const DdsTexture>(std::move(decoded))).first;
            ++resources.dds_decodes;
        }catch(const Error& e) {throw Error(e.code(),e.what(),Json::Object{{"required_dependency",key.first},{"purpose",uint32_t(key.second)},{"cause",e.context()}});}
    }
    projection.evidence["binding_verified"]=true;projection.evidence["file_loaded"]=true;
    projection.evidence["bound_source"]=assets::source_json(found->second->file->source);
    projection.evidence["binding_authority"]="actual BC4 linear scalar purpose; not an AO or PBR role alias";
    return found->second;
}
void append_two_layer_surface(LitAsset& result,Resources& resources,const StarfieldGeometryBinding& binding,
    uint32_t mesh_slot,StarfieldShadingMesh shading,OpaqueTwoLayerProjection projection) {
    validate_selected_binding(binding,mesh_slot);validate_counts(shading,binding,mesh_slot);
    const auto context=mesh_context(shading,binding,mesh_slot);
    const auto count=shading.mesh.vertices.size();const auto& streams=shading.surface_streams;
    admit(count>0&&!shading.mesh.indices.empty()&&shading.mesh.indices.size()%3==0,"Two-layer surface requires complete source triangles");
    admit(streams.rgba8.size()==shading.mesh.color_count&&streams.uv2.size()==shading.mesh.uv2_count,"Owned stream counts disagree with wire counts");
    admit((streams.rgba8.empty()||streams.rgba8.size()==count)&&(streams.uv2.empty()||streams.uv2.size()==count),"Partial surface streams cannot be consumed");
    for(const auto& frame:shading.frames) {
        for(float f:{frame.normal.x,frame.normal.y,frame.normal.z,frame.tangent.x,frame.tangent.y,frame.tangent.z})admit(std::isfinite(f),"Nonfinite source shading frame");
        admit((frame.normal.x!=0||frame.normal.y!=0||frame.normal.z!=0)&&(frame.tangent.x!=0||frame.tangent.y!=0||frame.tangent.z!=0)&&
            (frame.handedness==1||frame.handedness==-1),"Invalid source shading frame");
    }
    for(uint32_t index:shading.mesh.indices)admit(index<count,"Source triangle index exceeds vertices");
    auto& raster=projection.raster;
    admit(!raster.source.logical_path.empty()&&!raster.source.sha256.empty(),"Two-layer raster must retain actual CDB source identity");
    admit(raster.diffuse_logical.empty()&&(raster.root_template.empty()||raster.root_template=="reference-opaque-two-layer-v1")&&
        raster.uv_scale.x==1&&raster.uv_scale.y==1&&raster.uv_offset.x==0&&raster.uv_offset.y==0&&raster.wrap_u&&raster.wrap_v&&
        raster.alpha==1&&!raster.alpha_blend&&!raster.alpha_test,"Two-layer raster cannot proxy a diffuse/UV/alpha expression");
    raster.root_template="reference-opaque-two-layer-v1";
    const auto& b=projection.blender;
    unit(b.position);unit(b.effective_contrast_uniform);unit(b.mask_intensity);
    admit(uint32_t(b.vertex_channel)<=3&&(b.normal_mode==TwoLayerNormalMode::additive_xy||b.normal_mode==TwoLayerNormalMode::normalized_lerp),"Unknown two-layer blend control");
    admit(projection.blender_mask.purpose==ScalarMaskPurpose::blender&&projection.detail_mask.purpose==ScalarMaskPurpose::global_detail,"Scalar mask purpose swap");
    const auto layer_count=projection.third_layer?starfield_preview_layer_cap:2u;
    for(size_t layer=0;layer<layer_count;++layer)try {
        auto& p=layer<2?projection.layers[layer]:projection.third_layer->layer;unit(p.normal_strength);validate_uv_stream(p.uv,shading);
        admit(p.color_transform.operation==LitColorOperation::identity||p.color_transform.operation==LitColorOperation::multiply||p.color_transform.operation==LitColorOperation::lerp,"Unknown color operation");
        for(float f:p.color_transform.linear_tint)unit(f);
        for(size_t role=0;role<5;++role)validate_channel(p.bindings[role],role);
    }catch(const Error& e) {throw Error(e.code(),e.what(),Json::Object{{"layer_index",layer},{"cause",e.context()}});}
    for(auto* mask:{&projection.blender_mask,&projection.detail_mask}) {
        validate_mask(*mask);validate_uv_stream(mask->uv,shading);
    }
    if(const auto& third=projection.third_layer) {
        admit(resources.texture_degradations!=nullptr,"Third layer is export-preview only");
        const auto& blend=third->blender;
        unit(blend.position);unit(blend.effective_contrast_uniform);unit(blend.mask_intensity);
        admit(uint32_t(blend.vertex_channel)<=3&&uint32_t(blend.normal_mode)<=1,"Unknown third-layer blend controls");
        admit(!blend.use_vertex_mask||streams.rgba8.size()==count,"Third layer requires authored vertex colors");
        admit(third->mask.purpose==ScalarMaskPurpose::blender,"Third layer requires a blender-purpose mask");
        validate_mask(third->mask);validate_uv_stream(third->mask.uv,shading);
    }
    const auto bytes=surface_stream_bytes(streams);
    uint64_t total=geometry_bytes(count,shading.frames.size(),shading.mesh.indices.size());
    charge(total,bytes,resources.limits?resources.limits->max_geometry_bytes:std::numeric_limits<uint64_t>::max(),"Two-layer saved payload exceeds object budget");
    auto inputs=std::make_shared<OpaqueTwoLayerInputs>();
    if(projection.third_layer)inputs->third_layer.emplace();
    for(size_t layer=0;layer<layer_count;++layer) {
        auto& out=layer<2?inputs->layers[layer]:inputs->third_layer->layer;
        out.projection=std::move(layer<2?projection.layers[layer]:projection.third_layer->layer);
        for(size_t role=0;role<5;++role)try {out.textures[role]=bind_channel(resources,out.projection.bindings[role],role);}
        catch(const Error& e) {throw Error(e.code(),e.what(),Json::Object{{"layer_index",layer},{"role",role_names[role]},{"cause",e.context()}});}
        out.projection.evidence["all_required_channel_bindings_verified"]=true;
    }
    inputs->blender=std::move(projection.blender);inputs->detail_enabled=projection.detail_enabled;
    // Always load BOTH purposes, even if detail/vertex/channels are off or Red0.
    inputs->blender_mask.texture=bind_scalar_mask(resources,projection.blender_mask);
    inputs->blender_mask.projection=std::move(projection.blender_mask);
    inputs->detail_mask.texture=bind_scalar_mask(resources,projection.detail_mask);
    inputs->detail_mask.projection=std::move(projection.detail_mask);
    if(inputs->third_layer) {
        auto& t=*inputs->third_layer;auto& p=*projection.third_layer;
        t.blender=std::move(p.blender);
        t.mask.texture=bind_scalar_mask(resources,p.mask);t.mask.projection=std::move(p.mask);
    }
    projection.evidence["all_required_channel_bindings_verified"]=true;
    projection.evidence["both_scalar_mask_purposes_verified"]=true;
    inputs->evidence=std::move(projection.evidence);
    LitSurfaceInputs input;input.frames=std::move(shading.frames);input.two_layer=std::move(inputs);
    input.surface_streams=std::make_shared<const LitVertexStreams>(std::move(shading.surface_streams));
    validate_surface_input_arm(input);
    Surface surface;surface.block_index=binding.geometry_block;surface.name=binding.name;surface.world=binding.nif_root_transform;
    surface.vertices=std::move(shading.mesh.vertices);surface.indices=std::move(shading.mesh.indices);
    raster.metadata=Json::Object{{"projection",std::move(raster.metadata)},{"material_projection",input.two_layer->evidence}};
    surface.material=std::move(raster);
    surface.metadata=Json::Object{{"mode","reference-studio-ggx-v1"},{"authority","reference-not-game"},
        {"expression","reference-opaque-two-layer-v1"},{"binding",starfield_geometry_binding_to_json(binding)}};
    surface.metadata["external_mesh"]=std::move(shading.mesh.metadata);surface.metadata["shading_frame"]=std::move(shading.evidence);
    surface.metadata["mesh_source"]=assets::source_json(shading.mesh.source);
    surface.metadata["surface_stream_bytes"]=bytes;
    surface.metadata["typed_mesh_context"]=Json::Object{{"vertex_count",context.vertex_count},{"uv1_count",context.uv1_count},
        {"uv2_count",context.uv2_count},{"color_count",context.color_count},{"static_lighting_property",context.static_lighting_property}};
    surface.metadata["stream_application"]="explicit two-layer typed consumer; generic external-mesh metadata retains its parsing-only scope";
    for(const auto& vertex:surface.vertices)expand_bounds(result.base.world_bounds,transform_point(surface.world,vertex.position));
    result.base.surfaces.push_back(std::move(surface));result.inputs.push_back(std::move(input));
}
void Resources::add_source(const SourceFile& source) {
    for(const auto& prior:base.required_files)
        if(prior.logical_path==source.logical_path&&prior.physical_path==source.physical_path&&prior.sha256==source.sha256)return;
    base.required_files.push_back(source);
}
void Resources::charge_file(const FileData& file) {
    if(!limits)return;
    for(const auto* prior:charged) {
        if(prior==&file)return;
        if(!file.source.physical_path.empty()&&!file.source.sha256.empty()&&
            prior->source.physical_path==file.source.physical_path&&prior->source.sha256==file.source.sha256&&
            prior->bytes.size()==file.bytes.size())return;
    }
    charge(input_bytes,file.bytes.size(),limits->max_input_bytes,"Lit object distinct input byte budget exceeded");
    charged.push_back(&file);
}
std::shared_ptr<const FileData> Resources::required(std::string_view name) {
    const auto path=normalize_logical_path(name);const auto found=files.find(path);
    if(found!=files.end())return found->second;
    std::shared_ptr<const FileData> file;
    try {file=provider.read(path);++provider_reads;}
    catch(const Error& e) {throw Error(e.code(),e.what(),Json::Object{{"required_dependency",path},{"input",logical_nif},{"detail",e.context()}});}
    if(!file)throw Error("missing_asset","Resource provider returned no file",Json::Object{{"required_dependency",path}});
    // Unknown file size is charged AFTER provider return, BEFORE decode/cache.
    // Provider max_file_bytes, not this aggregate counter, bounds its allocation.
    try {charge_file(*file);}
    catch(const Error& e) {throw Error(e.code(),e.what(),Json::Object{{"required_dependency",path},{"input",logical_nif},{"detail",e.context()}});}
    files.emplace(path,file);add_source(file->source);return file;
}
void validate_selected_binding(const StarfieldGeometryBinding& binding,uint32_t mesh_slot) {
    if(!binding.static_lighting_property)
        throw Error("unsupported_feature","Selected geometry did not establish the static BSLighting reset path");
    const auto& matrix=binding.nif_root_transform.m;
    for(float value:matrix)if(!std::isfinite(value))throw Error("malformed_input","Nonfinite NIF-root transform");
    const double determinant=double(matrix[0])*(double(matrix[5])*matrix[10]-double(matrix[6])*matrix[9])-
        double(matrix[1])*(double(matrix[4])*matrix[10]-double(matrix[6])*matrix[8])+
        double(matrix[2])*(double(matrix[4])*matrix[9]-double(matrix[5])*matrix[8]);
    if(!std::isfinite(determinant)||determinant<=0)
        throw Error("negative_determinant","Selected geometry requires a positive NIF-root determinant");
    if(!binding.mesh_slots.at(mesh_slot).present)throw Error("missing_geometry_slot","Selected mesh slot is absent");
}
void validate_counts(const StarfieldShadingMesh& shading,const StarfieldGeometryBinding& binding,uint32_t mesh_slot) {
    const auto& slot=binding.mesh_slots.at(mesh_slot);const auto& mesh=shading.mesh;
    if(mesh.vertices.size()!=slot.vertex_count||mesh.indices.size()!=slot.index_count||shading.frames.size()!=slot.vertex_count)
        throw Error("geometry_count_mismatch","NIF slot counts do not match external mesh/frame counts",
            Json::Object{{"geometry_block",binding.geometry_block},{"mesh_slot",mesh_slot},
                {"declared_vertices",slot.vertex_count},{"actual_vertices",mesh.vertices.size()},
                {"actual_frames",shading.frames.size()},{"declared_indices",slot.index_count},{"actual_indices",mesh.indices.size()}});
}
StarfieldBaseMapContext mesh_context(const StarfieldShadingMesh& shading,const StarfieldGeometryBinding& binding,uint32_t mesh_slot) {
    const auto& mesh=shading.mesh;
    return {binding.mesh_slots.at(mesh_slot).vertex_count,mesh.uv1_count,mesh.uv2_count,mesh.color_count,binding.static_lighting_property};
}
void append_surface(LitAsset& result,Resources& resources,const StarfieldGeometryBinding& binding,uint32_t mesh_slot,
    StarfieldShadingMesh shading,StarfieldLitMaterial projection,bool allow_authored_color) {
    using namespace assets;
    auto& base=result.base;auto& mesh=shading.mesh;
    const auto context=mesh_context(shading,binding,mesh_slot);
    LitSurfaceInputs inputs;inputs.frames=std::move(shading.frames);
    for(size_t i=0;i<projection.bindings.size();++i) {
        auto& channel=projection.bindings[i];
        if(channel.kind!=LitBindingKind::texture&&!channel.logical_path.empty())
            throw Error("invalid_lit_binding","A constant cannot carry a file path");
        if(channel.kind==LitBindingKind::texture&&channel.logical_path.empty())
            throw Error("invalid_lit_binding","A texture binding requires an actual path");
        const bool was_file=channel.kind==LitBindingKind::texture;
        inputs.textures[i]=bind_channel(resources,channel,i);
        if(i==0&&was_file&&!inputs.textures[i])projection.base.diffuse_logical.clear();
    }
    const auto& color=projection.bindings[0];
    if(color.kind==LitBindingKind::texture) {
        if(!inputs.textures[0]||projection.base.diffuse_logical!=color.logical_path)
            throw Error("invalid_lit_binding","Lit base diffuse must be the actual color texture binding");
    } else {
        if(!allow_authored_color||color.kind!=LitBindingKind::authored_constant||
            !projection.base.diffuse_logical.empty()||inputs.textures[0])
            throw Error("invalid_lit_binding","Lit base diffuse must be the actual color texture binding");
        for(float value:color.constant)if(!std::isfinite(value)||value<0||value>1)
            throw Error("invalid_lit_binding","Authored color must be finite shader-domain RGBA in [0,1]");
    }
    if(projection.decal&&resources.texture_degradations) {
        auto& decal=*projection.decal;
        if(!decal.opacity_path.empty()) {
            ScalarMaskProjection mask;
            mask.purpose=ScalarMaskPurpose::decal_opacity;
            mask.kind=ScalarMaskKind::texture;
            mask.logical_path=decal.opacity_path;
            try {inputs.decal_opacity=bind_scalar_mask(resources,mask);}
            catch(const Error& e) {
                if(e.code()!="missing_asset"&&e.code()!="unsupported_format"&&e.code()!="malformed_input")throw;
                // Losing the mask must not paint a white quad or discard its
                // parent model. Suppress only this decal and report the loss.
                resources.texture_degradations->push_back("decal_opacity_unavailable:block "+
                    std::to_string(binding.geometry_block)+":"+decal.opacity_path+":"+std::string(e.code()));
                decal.opacity_path.clear();decal.overall_alpha=0;
            }
        }
        projection.base.alpha=decal.overall_alpha;
        projection.base.preview_alpha_blend=projection.base.alpha_blend=true;
        projection.base.z_write=false;
    }
    projection.evidence["diffuse_binding_verified"]=true;
    projection.evidence["all_required_channel_bindings_verified"]=true;
    projection.base.metadata=projection.evidence;
    Surface surface;surface.block_index=binding.geometry_block;surface.name=binding.name;surface.world=binding.nif_root_transform;
    surface.vertices=std::move(mesh.vertices);surface.indices=std::move(mesh.indices);
    surface.material=projection.base;surface.diffuse=inputs.textures[0];
    if(surface.material.emissive&&!surface.material.emissive->logical_texture.empty()) {
        if(!surface.diffuse||surface.material.emissive->logical_texture!=color.logical_path)
            throw Error("invalid_lit_binding","Emission source is not the retained Layer0 color");
        surface.emissive_texture=surface.diffuse;
    }
    surface.metadata=Json::Object{{"mode","reference-studio-ggx-v1"},{"authority","reference-not-game"},
        {"geometry_block",binding.geometry_block},{"mesh_slot",mesh_slot},{"binding",starfield_geometry_binding_to_json(binding)},
        {"external_mesh",std::move(mesh.metadata)},{"shading_frame",std::move(shading.evidence)},
        {"material_projection",projection.evidence},
        {"typed_mesh_context",Json::Object{{"vertex_count",context.vertex_count},{"uv1_count",context.uv1_count},
            {"uv2_count",context.uv2_count},{"color_count",context.color_count},{"static_lighting_property",context.static_lighting_property}}}};
    for(const auto& vertex:surface.vertices)expand_bounds(base.world_bounds,transform_point(surface.world,vertex.position));
    inputs.material=std::move(projection);base.surfaces.push_back(std::move(surface));result.inputs.push_back(std::move(inputs));
}
} // namespace bgs::scene::lit_assembly
