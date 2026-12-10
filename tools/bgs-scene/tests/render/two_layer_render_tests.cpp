// Reuse only the established synthetic DDS/plane and guarded output helpers.
// The renamed legacy entry point is never invoked by this driver.
#define main two_layer_unused_legacy_main
#include "lit_render_tests.cpp"
#undef main
#include "../../src/render/two_layer_internal.hpp"
#include <iterator>

#ifdef _WIN32
namespace {
LitAsset layered_plane() {
    auto a=plane(); auto& s=a.base.surfaces[0]; auto& in=a.inputs[0];
    s.diffuse.reset(); s.material=LocalMaterial{};
    s.material.root_template="reference-opaque-two-layer-v1";
    in.material=StarfieldLitMaterial{}; in.textures={};
    auto layers=std::make_shared<OpaqueTwoLayerInputs>();
    for(size_t i=0;i<2;++i) {
        auto& p=layers->layers[i].projection;
        p.bindings[0]={LitBindingKind::authored_constant,"",i==0?
            std::array<float,4>{.2f,.4f,.6f,1}:std::array<float,4>{.8f,.3f,.1f,1},Json{}};
        p.bindings[1].constant={0,0,1,1};
        p.bindings[2]={LitBindingKind::authored_constant,"",{i==0?.2f:.8f,0,0,1},Json{}};
        p.bindings[3]={LitBindingKind::authored_constant,"",{i==0?.1f:.7f,0,0,1},Json{}};
        p.bindings[4]={LitBindingKind::authored_constant,"",{i==0?.9f:.3f,0,0,1},Json{}};
    }
    layers->blender.use_vertex_mask=true; layers->blender.use_detail_mask=true; layers->detail_enabled=true;
    layers->blender_mask.projection.kind=ScalarMaskKind::texture;
    layers->blender_mask.projection.logical_path="generated/blender.dds";
    layers->blender_mask.texture=map(TextureFormat::Bc4Unorm,128);
    layers->detail_mask.projection.purpose=ScalarMaskPurpose::global_detail;
    layers->detail_mask.projection.kind=ScalarMaskKind::texture;
    layers->detail_mask.projection.logical_path="generated/detail.dds";
    layers->detail_mask.texture=map(TextureFormat::Bc4Unorm,192);
    auto streams=std::make_shared<LitVertexStreams>();
    streams->rgba8.assign(4,{128,83,17,201});
    streams->uv2.assign(4,{.125f,.875f});
    in.two_layer=layers; in.surface_streams=streams;
    return a;
}
std::shared_ptr<OpaqueTwoLayerInputs> edit_layers(LitAsset& a) {
    auto p=std::make_shared<OpaqueTwoLayerInputs>(*a.inputs[0].two_layer);
    a.inputs[0].two_layer=p; return p;
}
lit_detail::GeometryReadbackResult geometry(const LitAsset& a,const LitRenderOptions& o) {
    std::vector<LitDrawView> views;
    for(size_t i=0;i<a.inputs.size();++i) views.push_back({&a.base.surfaces[i],&a.inputs[i],a.base.surfaces[i].world});
    return lit_detail::render_lit_draws_geometry_readback(views,o);
}
void save_geometry(const std::filesystem::path& root,const std::string& name,
    const lit_detail::GeometryReadbackResult& r) {
    bytes(root/(name+".base-metal.rgba32f"),r.base_metal.data(),r.base_metal.size()*sizeof(float));
    bytes(root/(name+".geometry-normal-rough.rgba32f"),r.normal_rough.data(),r.normal_rough.size()*sizeof(float));
    bytes(root/(name+".ao-coverage.rg32f"),r.ao_coverage.data(),r.ao_coverage.size()*sizeof(float));
    bytes(root/(name+".display.rgba8"),r.lit.display.rgba.data(),r.lit.display.rgba.size());
    for(const auto& [suffix,data]:std::array<std::pair<const char*,const std::vector<float>*>,4>{{
        {"linear-hdr",&r.lit.linear_hdr},{"normal-roughness",&r.lit.normal_roughness},
        {"diffuse",&r.lit.diffuse},{"specular",&r.lit.specular}}})
        bytes(root/(name+"."+suffix+".rgba32f"),data->data(),data->size()*sizeof(float));
    json(root/(name+".json"),r.lit.metadata);
}
void save_input_payloads(const std::filesystem::path& root,const std::string& name,const LitAsset& a) {
    // Actual owned input streams, not inferred vertex colours from metadata.
    for(size_t i=0;i<a.inputs.size();++i) {
        const auto stem=name+".draw"+std::to_string(i); const auto& s=a.base.surfaces[i]; const auto& in=a.inputs[i];
        bytes(root/(stem+".vertex20"),s.vertices.data(),s.vertices.size()*sizeof(Vertex));
        bytes(root/(stem+".frame28"),in.frames.data(),in.frames.size()*sizeof(ShadingFrame));
        bytes(root/(stem+".index32"),s.indices.data(),s.indices.size()*sizeof(uint32_t));
        if(in.surface_streams) {
            const auto& streams=*in.surface_streams;
            bytes(root/(stem+".rgba8"),streams.rgba8.data(),streams.rgba8.size()*4);
            bytes(root/(stem+".uv2"),streams.uv2.data(),streams.uv2.size()*sizeof(Vec2));
        }
        auto save_map=[&](const std::shared_ptr<const DdsTexture>& t,const std::string& label) {
            if(t) bytes(root/(stem+"."+label+".dds"),t->file->bytes.data(),t->file->bytes.size());
        };
        if(in.two_layer) {
            for(size_t l=0;l<2;++l) for(size_t k=0;k<5;++k)
                save_map(in.two_layer->layers[l].textures[k],"layer"+std::to_string(l)+"-role"+std::to_string(k));
            save_map(in.two_layer->blender_mask.texture,"blender"); save_map(in.two_layer->detail_mask.texture,"detail");
        } else for(size_t k=0;k<5;++k) save_map(in.textures[k],"legacy-role"+std::to_string(k));
    }
}
template<class T> Json captured_value(const T& value) {return Json(value);}
template<class T,size_t N> Json captured_value(const std::array<T,N>& value) {
    Json result=Json::array(); for(const auto& x:value) result.push_back(captured_value(x)); return result;
}
Json payload_identity(const std::string& path,const void* data,size_t size) {
    return Json::Object{{"path",path},{"bytes",size},
        {"sha256",sha256(std::span<const uint8_t>(static_cast<const uint8_t*>(data),size))}};
}
Json input_uv(const PbrUvProjection& p) {
    return Json::Object{{"source_channel",p.source_channel},{"coordinates",uint32_t(p.coordinates)},
        {"scale",Json::Array{p.scale.x,p.scale.y}},{"offset",Json::Array{p.offset.x,p.offset.y}},
        {"address",uint32_t(p.address)},{"evidence",p.evidence}};
}
Json input_raster(const LocalMaterial& m) {
    return Json::Object{{"source",Json::Object{{"logical_path",m.source.logical_path},
        {"physical_path",path_to_utf8(m.source.physical_path)},{"size",m.source.size},{"sha256",m.source.sha256}}},
        {"diffuse_logical",m.diffuse_logical},{"root_template",m.root_template},
        {"uv_scale",Json::Array{m.uv_scale.x,m.uv_scale.y}},{"uv_offset",Json::Array{m.uv_offset.x,m.uv_offset.y}},
        {"wrap_u",m.wrap_u},{"wrap_v",m.wrap_v},{"alpha",m.alpha},{"alpha_blend",m.alpha_blend},
        {"alpha_test",m.alpha_test},{"two_sided",m.two_sided},{"z_write",m.z_write},{"z_test",m.z_test},{"evidence",m.metadata}};
}
Json input_texture(const std::shared_ptr<const DdsTexture>& t,const std::string& filename) {
    if(!t) return Json();
    require(bool(t->file),"captured texture lacks actual FileData");
    Json mips=Json::array(); for(const auto& m:t->mips) mips.push_back(Json::Object{
        {"width",m.width},{"height",m.height},{"row_pitch",m.row_pitch},{"offset",m.offset},{"size_bytes",m.size_bytes}});
    return Json::Object{{"payload",payload_identity(filename,t->file->bytes.data(),t->file->bytes.size())},
        {"format_enum",uint32_t(t->format)},{"width",t->width},{"height",t->height},
        {"srgb_tagged",t->srgb_tagged},{"header_bytes",t->header_bytes},{"declared_dxgi_format",t->dxgi_format},
        {"source_logical_path",t->file->source.logical_path},{"source_sha256",t->file->source.sha256},{"mips",std::move(mips)}};
}
// Fixture-only camera reconstruction from the ACTUAL typed arguments and
// geometry, not from the independent expected vectors. Deliberately restricted
// to the existing locked, zero-angle fixture camera. This is prepared CPU input,
// NOT proof of the buffer uploaded by a failed GPU call. Successful draw receipts
// provide the independent uploaded CB hash/clip for external readback comparison.
void save_fixture_input_receipt(const std::filesystem::path& root,const std::string& name,
    const LitAsset& a,const LitRenderOptions& o) {
    require(a.inputs.size()==1 && a.base.surfaces.size()==1 && bool(a.inputs[0].two_layer),"capture expects one typed two-layer fixture");
    require(o.frame.camera.yaw_degrees==0 && o.frame.camera.pitch_degrees==0 &&
        o.frame.camera.target.has_value() && o.frame.camera.vertical_span.has_value(),"capture requires locked zero-angle camera");
    const auto& s=a.base.surfaces[0]; const auto& in=a.inputs[0]; const auto& t=*in.two_layer;
    const auto target=*o.frame.camera.target; const float span=*o.frame.camera.vertical_span;
    require(std::isfinite(span) && span>0 && o.frame.width>0 && o.frame.height>0,"invalid capture camera dimensions");
    double extent=0;
    for(const auto& v:s.vertices) extent=std::max(extent,std::abs(double(transform_point(s.world,v.position).y)-target.y));
    const double half_depth=std::max({extent,double(span)*.5,1.}),distance=half_depth*2,far_distance=half_depth*4;
    const double aspect=double(o.frame.width)/o.frame.height;
    Mat4 view,projection;
    view.m={1,0,0,-target.x,0,0,1,-target.z,0,1,0,float(distance-target.y),0,0,0,1};
    projection.m={float(2/(double(span)*aspect)),0,0,0,0,float(2/double(span)),0,0,0,0,float(1/far_distance),0,0,0,0,1};
    auto admitted=lit_detail::admit_two_layer_draw({&s,&in,s.world},o,0);
    auto& c=admitted.constants; c.clip=multiply(multiply(projection,view),s.world);
    const auto stem=name+".draw0";
    const auto cb_file=stem+".prepared-cb704.bin";
    bytes(root/cb_file,&c,sizeof(c));
    Json layers=Json::array();
    for(size_t l=0;l<2;++l) {
        const auto& layer=t.layers[l]; const auto& p=layer.projection; Json bindings=Json::array();
        for(size_t r=0;r<5;++r) {
            const auto& b=p.bindings[r];
            bindings.push_back(Json::Object{{"role",r},{"kind",uint32_t(b.kind)},{"logical_path",b.logical_path},
                {"constant",captured_value(b.constant)},{"evidence",b.evidence},
                {"texture",input_texture(layer.textures[r],stem+".layer"+std::to_string(l)+"-role"+std::to_string(r)+".dds")}});
        }
        layers.push_back(Json::Object{{"bindings",std::move(bindings)},{"uv",input_uv(p.uv)},
            {"normal_strength",p.normal_strength},{"color_transform",Json::Object{{"operation",uint32_t(p.color_transform.operation)},
                {"linear_tint",captured_value(p.color_transform.linear_tint)},{"evidence",p.color_transform.evidence}}},{"evidence",p.evidence}});
    }
    auto mask=[&](const ScalarMaskInputs& m,const char* label) {
        const auto& p=m.projection;
        return Json(Json::Object{{"purpose",uint32_t(p.purpose)},{"kind",uint32_t(p.kind)},{"logical_path",p.logical_path},
            {"linear_r",p.linear_r},{"uv",input_uv(p.uv)},{"evidence",p.evidence},
            {"texture",input_texture(m.texture,stem+"."+label+".dds")}});
    };
    const auto& streams=*in.surface_streams; Json rgba=Json::array(),uv2=Json::array();
    for(const auto& v:streams.rgba8) rgba.push_back(captured_value(v));
    for(const auto& v:streams.uv2) uv2.push_back(Json::Array{v.x,v.y});
    const auto& b=t.blender;
    Json legacy_bindings=Json::array(),legacy_textures=Json::array();
    for(size_t role=0;role<5;++role) {
        const auto& binding=in.material.bindings[role];
        legacy_bindings.push_back(Json::Object{{"kind",uint32_t(binding.kind)},{"logical_path",binding.logical_path},
            {"constant",captured_value(binding.constant)},{"evidence",binding.evidence}});
        legacy_textures.push_back(bool(in.textures[role]));
    }
    Json constants=Json::Object{{"clip",captured_value(c.clip.m)},{"world",captured_value(c.world.m)},
        {"normal",captured_value(c.normal.m)},{"uv",captured_value(c.uv)},{"values",captured_value(c.values)},
        {"modes",captured_value(c.modes)},{"tint",captured_value(c.tint)},{"layer_parameters",captured_value(c.layer_parameters)},
        {"uv_select_address",captured_value(c.uv_select_address)},{"position_contrast",captured_value(c.position_contrast)},
        {"blend_channels0",captured_value(c.blend_channels0)},{"blend_controls",captured_value(c.blend_controls)},
        {"mask_modes",captured_value(c.mask_modes)},{"mask_constants",captured_value(c.mask_constants)},
        {"vertex_controls",captured_value(c.vertex_controls)}};
    json(root/(name+".fixture-input-v2.json"),Json::Object{{"schema","two-layer-fixture-input/v2"},{"case_stem",name},
        {"capture_phase","constructed typed input before GPU call"},{"width",o.frame.width},{"height",o.frame.height},
        {"settings",lit_settings_to_json(o)},
        {"shape_colour_overlay",Json::Object{{"explicit",o.two_layer_display.has_value()},
            {"effective",!o.two_layer_display || o.two_layer_display->shape_colour_overlay}}},
        {"geometry",Json::Object{{"vertex20",payload_identity(stem+".vertex20",s.vertices.data(),s.vertices.size()*sizeof(Vertex))},
            {"frame28",payload_identity(stem+".frame28",in.frames.data(),in.frames.size()*sizeof(ShadingFrame))},
            {"index32",payload_identity(stem+".index32",s.indices.data(),s.indices.size()*sizeof(uint32_t))},
            {"world",captured_value(s.world.m)},{"surface_name",s.name},{"block_index",s.block_index}}},
        {"raster",input_raster(s.material)},{"surface_evidence",s.metadata},{"surface_diffuse_present",bool(s.diffuse)},
        {"legacy_prefix",Json::Object{{"material_base",input_raster(in.material.base)},
            {"bindings",std::move(legacy_bindings)},{"textures_present",std::move(legacy_textures)},
            {"normal_strength",in.material.normal_strength},{"evidence",in.material.evidence},
            {"color_transform",Json::Object{{"operation",uint32_t(in.material.color_transform.operation)},
                {"linear_tint",captured_value(in.material.color_transform.linear_tint)},{"evidence",in.material.color_transform.evidence}}}}},
        {"streams",Json::Object{{"rgba8",payload_identity(stem+".rgba8",streams.rgba8.data(),streams.rgba8.size()*4)},
            {"uv2",payload_identity(stem+".uv2",streams.uv2.data(),streams.uv2.size()*sizeof(Vec2))},
            {"rgba8_values",std::move(rgba)},{"uv2_values",std::move(uv2)}}},
        {"two_layer",Json::Object{{"layers",std::move(layers)},{"blender_mask",mask(t.blender_mask,"blender")},
            {"detail_mask",mask(t.detail_mask,"detail")},{"detail_enabled",t.detail_enabled},{"evidence",t.evidence},
            {"blender",Json::Object{{"position",b.position},{"effective_contrast_uniform",b.effective_contrast_uniform},
                {"mask_intensity",b.mask_intensity},{"vertex_channel",uint32_t(b.vertex_channel)},
                {"normal_mode",uint32_t(b.normal_mode)},{"use_vertex_mask",b.use_vertex_mask},{"use_detail_mask",b.use_detail_mask},
                {"channels",Json::Object{{"color",b.channels.color},{"metalness",b.channels.metalness},
                    {"roughness",b.channels.roughness},{"normal",b.channels.normal},{"occlusion",b.channels.occlusion}}},{"evidence",b.evidence}}}}},
        {"camera_input",Json::Object{{"yaw_degrees",o.frame.camera.yaw_degrees},{"pitch_degrees",o.frame.camera.pitch_degrees},
            {"target",Json::Array{target.x,target.y,target.z}},{"vertical_span",span}}},
        {"prepared_camera",Json::Object{{"view",captured_value(view.m)},{"projection",captured_value(projection.m)},
            {"depth_extent",extent},{"eye_distance",distance},{"far",far_distance},
            {"authority","fixture-only CPU reconstruction from actual options and geometry; not GPU readback"}}},
        {"prepared_constants",Json::Object{{"payload",payload_identity(cb_file,&c,sizeof(c))},{"fields",std::move(constants)},
            {"authority","actual CPU admission values plus fixture camera; upload not observed here"}}},
        {"endian","little"},{"gpu_call_started",false},{"gpu_success_claimed",false}});
}
lit_detail::GeometryReadbackResult record(const std::filesystem::path& root,const std::string& name,
    const LitAsset& a,const LitRenderOptions& o) {
    save_input_payloads(root,name,a);
    if(name.starts_with("D-") || name.starts_with("Duv03-")) save_fixture_input_receipt(root,name,a,o);
    auto r=geometry(a,o); save_geometry(root,name,r);
    require(r.lit.metadata["passes"]["lighting_draws"]==Json(1u),"two-layer repeated fullscreen light");
    return r;
}
double blend_weight(double b,double d,double colour,double position=.5,double contrast=1,double intensity=1) {
    const double q=(position-.5)*3.17,p=(q*q+1)*q+.5,c=std::max(contrast*std::min(position,1-position),.001);
    return std::clamp((b*d*colour*intensity-(p-c))/(2*c),0.,1.);
}
void check_channels(const lit_detail::GeometryReadbackResult& r,const LitRenderOptions& o,double w,
    const TwoLayerChannels& ch=TwoLayerChannels{}) {
    const auto c=center(o); const auto mask=c/2;
    numeric_close(r.ao_coverage[mask+1],1);
    const double left[]={.2,.4,.6},right[]={.8,.3,.1};
    for(size_t i=0;i<3;++i) numeric_close(r.base_metal[c+i],left[i]+(ch.color?w:0)*(right[i]-left[i]));
    numeric_close(r.base_metal[c+3],.1+(ch.metalness?w:0)*.6);
    numeric_close(r.normal_rough[c+3],.2+(ch.roughness?w:0)*.6);
    numeric_close(r.ao_coverage[mask],.9-(ch.occlusion?w:0)*.6);
    numeric_close(r.lit.diffuse[c+3],r.base_metal[c+3]);
    numeric_close(r.lit.specular[c+3],r.ao_coverage[mask]);
}
void bind_layer_normal(OpaqueTwoLayerInputs& p,size_t layer,int x,int y,float strength) {
    auto& l=p.layers[layer]; l.projection.normal_strength=strength;
    l.projection.bindings[1].kind=LitBindingKind::texture;
    l.projection.bindings[1].logical_path="generated/signed-normal.dds";
    l.textures[1]=map(TextureFormat::Bc5Snorm,x,y);
}
std::array<double,3> reference_normal(int x0,int y0,double strength0,int x1,int y1,double strength1,double w,TwoLayerNormalMode mode,bool enabled) {
    const double ax=x0/127.*strength0,ay=y0/127.*strength0,bx=x1/127.*strength1,by=y1/127.*strength1;
    const double az=std::sqrt(std::max(1-ax*ax-ay*ay,0.)),bz=std::sqrt(std::max(1-bx*bx-by*by,0.));
    double x=ax,y=ay,z=az;
    if(enabled) {
        if(mode==TwoLayerNormalMode::additive_xy) {x=ax+bx*w; y=ay+by*w; z=std::sqrt(std::max(1-x*x-y*y,0.));}
        else {x=ax+(bx-ax)*w; y=ay+(by-ay)*w; z=az+(bz-az)*w;}
    }
    const double length=std::sqrt(x*x+y*y+z*z); return {x/length,-z/length,y/length};
}
// Two uniform horizontal blocks; all vertices use one exact texel-centre UV.
// This tests independent UV/address selection without a nearest-vs-linear oracle.
std::shared_ptr<DdsTexture> split_mask(uint8_t left,uint8_t right) {
    auto t=map(TextureFormat::Bc4Unorm,left); auto file=std::make_shared<FileData>(*t->file);
    file->bytes.insert(file->bytes.end(),{right,right,0,0,0,0,0,0});
    file->bytes[16]=8; file->bytes[20]=16; file->source.size=file->bytes.size(); file->source.sha256=sha256(file->bytes);
    t->file=file; t->width=8; t->mips={{8,4,16,128,16}}; return t;
}
std::shared_ptr<DdsTexture> uniform_full_mips(TextureFormat format,int x,int y=0) {
    auto t=map(format,x,y); auto file=std::make_shared<FileData>(*t->file);
    const std::vector<uint8_t> block(file->bytes.begin()+128,file->bytes.end());
    for(uint32_t size:{2u,1u}) {
        const auto offset=file->bytes.size(); file->bytes.insert(file->bytes.end(),block.begin(),block.end());
        t->mips.push_back({size,size,static_cast<uint32_t>(block.size()),offset,block.size()});
    }
    auto word=[&](size_t at,uint32_t value){for(size_t k=0;k<4;++k) file->bytes[at+k]=uint8_t(value>>(8*k));};
    word(8,0xa1007); word(28,3); word(108,0x401008);
    file->source.size=file->bytes.size(); file->source.sha256=sha256(file->bytes); t->file=file; return t;
}
LitAsset independent_vector_fixture() {
    // Input specification only, frozen independently of this implementation.
    // Numerical expected outputs are NOT imported here; the independent reader
    // compares the raw files externally after the parent-run GPU execution.
    auto a=layered_plane(); auto p=edit_layers(a);
    p->layers[0].projection.bindings[0].constant={.125f,.25f,.5f,1};
    p->layers[1].projection.bindings[0].constant={.75f,.375f,.0625f,1};
    p->layers[0].projection.color_transform={LitColorOperation::multiply,{.5f,1,.25f,.875f},Json{}};
    p->layers[1].projection.color_transform={LitColorOperation::lerp,{.25f,.875f,.5f,.375f},Json{}};
    bind_layer_normal(*p,0,111,98,1); bind_layer_normal(*p,1,-63,37,.625f);
    p->layers[0].textures[1]=uniform_full_mips(TextureFormat::Bc5Snorm,111,98);
    p->layers[1].textures[1]=uniform_full_mips(TextureFormat::Bc5Snorm,-63,37);
    p->layers[0].projection.bindings[2].constant={.25f,0,0,1}; p->layers[1].projection.bindings[2].constant={.75f,0,0,1};
    p->layers[0].projection.bindings[3].constant={.125f,0,0,1}; p->layers[1].projection.bindings[3].constant={.875f,0,0,1};
    p->layers[0].projection.bindings[4].constant={.875f,0,0,1}; p->layers[1].projection.bindings[4].constant={.375f,0,0,1};
    p->blender_mask.texture=uniform_full_mips(TextureFormat::Bc4Unorm,128);
    p->detail_mask.texture=uniform_full_mips(TextureFormat::Bc4Unorm,192);
    for(auto& v:a.base.surfaces[0].vertices) v.uv={.25f,.75f};
    a.inputs[0].frames.assign(4,{{0,0,1},{0,1,0},-1});
    auto streams=std::make_shared<LitVertexStreams>(); streams->rgba8.assign(4,{128,83,17,127}); streams->uv2.assign(4,{.625f,.125f});
    a.inputs[0].surface_streams=streams;
    p->layers[0].projection.uv={1,PbrUvSet::first,{2,.5f},{-.125f,.0625f},PbrAddressMode::wrap,Json{}};
    p->layers[1].projection.uv={2,PbrUvSet::second,{.75f,3},{.1875f,-.25f},PbrAddressMode::clamp,Json{}};
    p->blender_mask.projection.uv={0,PbrUvSet::first,{4,2},{.125f,-.375f},PbrAddressMode::clamp,Json{}};
    p->detail_mask.projection.uv={3,PbrUvSet::second,{.5f,4},{-.25f,.3125f},PbrAddressMode::wrap,Json{}};
    return a;
}
void independent_vectors(const std::filesystem::path& root,const LitRenderOptions& o) {
    const char* ids[]={"nonzero-red128-all-mips-uniform","asymmetric-B17-G83-R201-A127","select-green83",
        "select-blue17","select-alpha127","actual-MacKit-zero-red-CONTROL","explicit-shape-overlay-off",
        "vertex-mask-off","blender-detail-mask-off","root-detail-disabled","contrast-position025-c02-intermediate-control",
        "contrast-position075-c02-intermediate-control","contrast-position045-c02-final-discriminator",
        "contrast-position055-c02-final-discriminator","normal-normalized-lerp","normal-channel-off","RGB-channel-off",
        "metal-channel-off","rough-channel-off","AO-channel-off","TBN-positive-handedness","TBN-backface-Z","opposing-XY-normal-degeneracy"};
    for(size_t i=0;i<std::size(ids);++i) {
        auto a=independent_vector_fixture(); auto p=edit_layers(a); auto settings=o;
        auto streams=std::make_shared<LitVertexStreams>(*a.inputs[0].surface_streams);
        if((i>=1 && i<=4) || i==12) streams->rgba8.assign(4,{201,83,17,127});
        if(i>=2 && i<=4) p->blender.vertex_channel=static_cast<MaskColorChannel>(i-1);
        if(i==5) streams->rgba8.assign(4,{0,0,0,255});
        a.inputs[0].surface_streams=streams;
        if(i==6) settings.two_layer_display=TwoLayerDisplaySettings{false};
        if(i==7 || i==13 || i==22) p->blender.use_vertex_mask=false;
        if(i==8 || i==22) p->blender.use_detail_mask=false;
        if(i==9) p->detail_enabled=false;
        if(i>=10 && i<=13) {
            const float positions[]={.25f,.75f,.45f,.55f}; p->blender.position=positions[i-10]; p->blender.effective_contrast_uniform=.2f;
        }
        if(i==14 || i==21 || i==22) p->blender.normal_mode=TwoLayerNormalMode::normalized_lerp;
        if(i==15) p->blender.channels.normal=false;
        if(i==16) p->blender.channels.color=false;
        if(i==17) p->blender.channels.metalness=false;
        if(i==18) p->blender.channels.roughness=false;
        if(i==19) p->blender.channels.occlusion=false;
        if(i==20) for(auto& f:a.inputs[0].frames) f.handedness=1;
        if(i==21) {
            a.base.surfaces[0].material.two_sided=true;
            for(size_t j=0;j<a.base.surfaces[0].indices.size();j+=3) std::swap(a.base.surfaces[0].indices[j+1],a.base.surfaces[0].indices[j+2]);
        }
        const auto stem=std::string("D-")+ids[i];
        if(i==22) {
            p->layers[0].textures[1]=uniform_full_mips(TextureFormat::Bc5Snorm,127,0);
            p->layers[1].textures[1]=uniform_full_mips(TextureFormat::Bc5Snorm,-127,0);
            p->layers[0].projection.normal_strength=p->layers[1].projection.normal_strength=1;
            p->blender_mask.texture.reset(); p->blender_mask.projection.kind=ScalarMaskKind::authored_constant;
            p->blender_mask.projection.logical_path.clear(); p->blender_mask.projection.linear_r=.5f;
            save_input_payloads(root,stem,a);
            save_fixture_input_receipt(root,stem,a,settings);
            for(size_t layer=0;layer<2;++layer) {
                const auto& file=*p->layers[layer].textures[1]->file;
                bytes(root/(stem+".input-normal"+std::to_string(layer)+".dds"),file.bytes.data(),file.bytes.size());
            }
            bytes(root/(stem+".input.frame28"),a.inputs[0].frames.data(),a.inputs[0].frames.size()*sizeof(ShadingFrame));
            bytes(root/(stem+".input.vertex20"),a.base.surfaces[0].vertices.data(),a.base.surfaces[0].vertices.size()*sizeof(Vertex));
            bytes(root/(stem+".input.index32"),a.base.surfaces[0].indices.data(),a.base.surfaces[0].indices.size()*sizeof(uint32_t));
            json(root/(stem+".input.json"),Json::Object{{"case_id",ids[i]},{"blender_constant",.5},
                {"strength0",1},{"strength1",1},{"normal_mode","normalized_lerp"},
                {"use_vertex_mask",false},{"use_detail_mask",false},{"settings",lit_settings_to_json(settings)}});
            try {geometry(a,settings); throw std::runtime_error("sampled normal degeneracy was accepted");}
            catch(const Error& e) {
                require(e.code()=="invalid_two_layer_normal","wrong degeneracy error");
                json(root/(stem+".error.json"),Json::Object{{"case_id",ids[i]},{"code",e.code()},
                    {"message",e.what()},{"context",e.context()},{"render_returned",false}});
            }
        } else {
            const auto r=record(root,stem,a,settings);
            numeric_close(r.ao_coverage[center(settings)/2+1],1);
        }
    }
}
void independent_uv_probes03(const std::filesystem::path& root,const LitRenderOptions& o) {
    // Frozen INPUT block bytes, not samples copied from an expected result.
    // Original eight split-block cases remain separate and are not relabelled.
    const std::array<std::array<uint8_t,8>,4> blocks{{
        {{0xff,0x00,0x10,0x9d,0xf5,0xa6,0xf0,0x2e}},
        {{0xff,0x00,0xa2,0xf1,0x2e,0x30,0x95,0xf5}},
        {{0xff,0x00,0x30,0x95,0x77,0xa2,0xb1,0x3e}},
        {{0xff,0x00,0x82,0xb9,0x3e,0x34,0x94,0x77}}}};
    const char* owners[]={"layer0","layer1","blender","detail"};
    for(size_t owner=0;owner<4;++owner) {
        auto a=independent_vector_fixture(); auto p=edit_layers(a);
        auto texture=uniform_full_mips(TextureFormat::Bc4Unorm,255);
        auto file=std::make_shared<FileData>(*texture->file);
        for(const auto& mip:texture->mips)
            std::copy(blocks[owner].begin(),blocks[owner].end(),file->bytes.begin()+mip.offset);
        file->source.size=file->bytes.size(); file->source.sha256=sha256(file->bytes); texture->file=file;
        for(auto& layer:p->layers) {
            layer.textures[1]=uniform_full_mips(TextureFormat::Bc5Snorm,0,0);
            layer.projection.normal_strength=1;
        }
        p->blender.use_vertex_mask=false; p->blender.use_detail_mask=false;
        p->blender.position=.5f; p->blender.effective_contrast_uniform=1; p->blender.mask_intensity=1;
        if(owner==0 || owner==1) {
            auto& layer=p->layers[owner]; layer.projection.bindings[2].kind=LitBindingKind::texture;
            layer.projection.bindings[2].logical_path="generated/selector-roughness.dds"; layer.textures[2]=texture;
            p->blender.channels.roughness=owner==1;
        }
        if(owner!=2) {
            p->blender_mask.texture.reset(); p->blender_mask.projection.kind=ScalarMaskKind::authored_constant;
            p->blender_mask.projection.logical_path.clear(); p->blender_mask.projection.linear_r=1;
        }
        if(owner>=2) {
            for(size_t l=0;l<2;++l) {
                p->layers[l].projection.bindings[0].constant={float(l),float(l),float(l),1};
                p->layers[l].projection.color_transform=LitColorTransform{};
            }
            if(owner==2) p->blender_mask.texture=texture;
            else {p->detail_mask.texture=texture; p->blender.use_detail_mask=true; p->detail_enabled=true;}
        }
        const auto stem=std::string("Duv03-")+owners[owner];
        const auto r=record(root,stem,a,o);
        numeric_close(r.ao_coverage[center(o)/2+1],1);
        json(root/(stem+".observation-map-v1.json"),Json::Object{{"schema","two-layer-uv-probe-observation/v1"},
            {"probe_owner",owners[owner]},{"case_stem",stem},
            {"buffer",stem+(owner<2?".geometry-normal-rough.rgba32f":".base-metal.rgba32f")},
            {"component",owner<2?3u:0u},{"sample_x",o.frame.width/2},{"sample_y",o.frame.height/2},
            {"native_numerical_comparison_performed",false},{"input_receipt",stem+".fixture-input-v2.json"}});
    }
}
void run_two_layer_cases(const std::filesystem::path& root) {
    auto o=options(); const auto c=center(o); const double B=128/255.,D=192/255.,C=128/255.;
    const auto base=layered_plane();
    const double w=blend_weight(B,D,C); require(w>0 && w<1,"nonzero mixed fixture");
    auto first=record(root,"nonzero",base,o); check_channels(first,o,w);
    require(first.lit.metadata["two_layer_backend"]["geometry_draws"]==Json(size_t(1)),"wrong variant count");
    require(first.lit.metadata["draw_view_budget"]["geometry_payload_bytes"]==Json(uint64_t(4*20+4*28+6*4+4*4+4*8)),"stream geometry budget");
    require(first.lit.metadata["budgets"]["upload_bytes"]==Json(uint64_t(4*20+4*28+6*4+4*4+4*8+16+352+80+704)),"exact uploaded byte count");
    // Product wrapper and private seam share passes, not an alternative renderer.
    const auto wrapper=render_lit_warp(base,o);
    require(wrapper.linear_hdr==first.lit.linear_hdr && wrapper.normal_roughness==first.lit.normal_roughness &&
        wrapper.diffuse==first.lit.diffuse && wrapper.specular==first.lit.specular && wrapper.display.rgba==first.lit.display.rgba,
        "private readback changed product pixels");
    for(uint32_t channel=0;channel<4;++channel) {
        auto a=base; auto p=edit_layers(a); p->blender.vertex_channel=static_cast<MaskColorChannel>(channel);
        const double colours[]={128/255.,83/255.,17/255.,201/255.};
        check_channels(record(root,"vertex-channel-"+std::to_string(channel),a,o),o,blend_weight(B,D,colours[channel]));
    }
    for(size_t flag=0;flag<4;++flag) {
        auto a=base; auto p=edit_layers(a); auto settings=o;
        double expected=w;
        if(flag==0) {p->blender.use_vertex_mask=false; expected=blend_weight(B,D,1);}
        if(flag==1) {p->blender.use_detail_mask=false; expected=blend_weight(B,1,C);}
        if(flag==2) {p->detail_enabled=false; expected=blend_weight(B,1,C);}
        if(flag==3) {settings.two_layer_display=TwoLayerDisplaySettings{false}; expected=blend_weight(B,D,1);}
        check_channels(record(root,"mask-switch-"+std::to_string(flag),a,settings),settings,expected);
    }
    for(size_t flag=0;flag<5;++flag) {
        auto a=base; auto p=edit_layers(a); auto& ch=p->blender.channels;
        if(flag==0) ch.color=false; if(flag==1) ch.metalness=false; if(flag==2) ch.roughness=false;
        if(flag==3) ch.occlusion=false; if(flag==4) ch.normal=false;
        check_channels(record(root,"channel-off-"+std::to_string(flag),a,o),o,w,ch);
    }
    // Interior non-saturated contrast cases distinguish uniform from 1-uniform.
    for(float position:{.48f,.52f,.25f,.75f}) {
        auto a=base; auto p=edit_layers(a); p->blender.position=position; p->blender.effective_contrast_uniform=.2f;
        p->blender.use_vertex_mask=false; p->blender.use_detail_mask=false;
        check_channels(record(root,"contrast-"+std::to_string(position),a,o),o,blend_weight(B,1,1,position,.2));
    }
    for(auto operation:{LitColorOperation::multiply,LitColorOperation::lerp}) {
        auto a=base; auto p=edit_layers(a);
        p->layers[0].projection.color_transform={operation,{.5f,.25f,.75f,0},Json{}};
        p->layers[1].projection.color_transform={operation,{.3f,.6f,.2f,.4f},Json{}};
        const auto r=record(root,"tint-"+std::to_string(uint32_t(operation)),a,o);
        const double left[]={.2,.4,.6},right[]={.8,.3,.1},lt[]={.5,.25,.75},rt[]={.3,.6,.2};
        for(size_t k=0;k<3;++k) {
            const double l=operation==LitColorOperation::multiply?left[k]*lt[k]:left[k];
            const double r1=operation==LitColorOperation::multiply?right[k]*rt[k]:right[k]*.6+rt[k]*.4;
            numeric_close(r.base_metal[c+k],l+(r1-l)*w);
        }
        numeric_close(r.ao_coverage[c/2+1],1); // Tint alpha is not source opacity.
    }
    {
        auto a=base; auto p=edit_layers(a);
        auto streams=std::make_shared<LitVertexStreams>(*a.inputs[0].surface_streams);
        streams->rgba8.clear(); streams->uv2.clear(); a.inputs[0].surface_streams=streams;
        rejects([&]{render_lit_warp(a,o);},"invalid_lit_binding");
        auto settings=o; settings.two_layer_display=TwoLayerDisplaySettings{false};
        check_channels(record(root,"explicit-white-no-streams",a,settings),settings,blend_weight(B,D,1));
        // Zero Red never routes to the old shader or drops second dependencies.
        streams->rgba8.assign(4,{0,83,17,201}); a.inputs[0].surface_streams=streams;
        auto r=record(root,"zero-red-new-variant",a,o); check_channels(r,o,0);
        require(r.lit.metadata["two_layer_backend"]["geometry_draws"]==Json(size_t(1)),"zero Red bypassed new variant");
    }
    {
        auto a=base; auto p=edit_layers(a);
        // Seven real synthetic resources in the retained reference roles. This
        // does not stand in for the staged real-asset role qualification.
        p->layers[0].projection.bindings[0]={LitBindingKind::texture,"generated/colour.dds",{0,0,0,1},Json{}};
        p->layers[0].textures[0]=map(TextureFormat::Rgba8,64,128,192);
        bind_layer_normal(*p,0,30,-20,.4f); bind_layer_normal(*p,1,-40,60,.7f);
        for(size_t l=0;l<2;++l) {
            p->layers[l].projection.bindings[2]={LitBindingKind::texture,"generated/roughness.dds",{0,0,0,1},Json{}};
            p->layers[l].textures[2]=map(TextureFormat::Bc4Unorm,l==0?64:192);
        }
        auto streams=std::make_shared<LitVertexStreams>(*a.inputs[0].surface_streams); streams->rgba8.assign(4,{0,83,17,201});
        a.inputs[0].surface_streams=streams;
        auto r=record(root,"seven-resources-zero-red",a,o);
        require(r.lit.metadata["draw_view_budget"]["texture_payload_bytes"]==Json(uint64_t(128)),"zero weight dropped one of seven uploads");
        const double encoded[]={64/255.,128/255.,192/255.};
        for(size_t k=0;k<3;++k) numeric_close(r.base_metal[c+k],std::pow((encoded[k]+.055)/1.055,2.4),1e-4);
        numeric_close(r.normal_rough[c+3],64/255.);
        p=edit_layers(a); p->layers[1].textures[2].reset();
        rejects([&]{render_lit_warp(a,o);},"invalid_lit_binding");
    }
    for(auto mode:{TwoLayerNormalMode::additive_xy,TwoLayerNormalMode::normalized_lerp}) for(bool enabled:{false,true}) {
        auto a=base; auto p=edit_layers(a);
        bind_layer_normal(*p,0,127,96,.95f); bind_layer_normal(*p,1,-50,100,.6f);
        p->blender.normal_mode=mode; p->blender.channels.normal=enabled;
        const auto r=record(root,"normal-"+std::to_string(uint32_t(mode))+"-"+std::to_string(enabled),a,o);
        const auto expected=reference_normal(127,96,.95f,-50,100,.6f,w,mode,enabled);
        for(size_t k=0;k<3;++k) numeric_close(r.normal_rough[c+k],expected[k],1e-4);
    }
    for(float sign:{-1.f,1.f}) {
        auto a=base; auto p=edit_layers(a); bind_layer_normal(*p,0,0,100,.6f); bind_layer_normal(*p,1,0,0,1);
        for(auto& frame:a.inputs[0].frames) frame.handedness=sign;
        const auto r=record(root,"handedness-"+std::to_string(sign),a,o);
        const auto expected=reference_normal(0,100,.6f,0,0,1,w,TwoLayerNormalMode::additive_xy,true);
        numeric_close(r.normal_rough[c+2],sign*expected[2]);
    }
    // Each of the four UV owners changes alone; the other three stay fixed.
    for(size_t owner=0;owner<4;++owner) for(bool clamp:{false,true}) {
        auto a=base; auto p=edit_layers(a);
        for(auto& v:a.base.surfaces[0].vertices) v.uv={.3125f,.625f};
        auto streams=std::make_shared<LitVertexStreams>(*a.inputs[0].surface_streams);
        streams->uv2.assign(4,{.8125f,.625f}); a.inputs[0].surface_streams=streams;
        p->blender.use_vertex_mask=false; p->blender.use_detail_mask=true;
        for(size_t l=0;l<2;++l) {
            p->layers[l].projection.bindings[2]={LitBindingKind::texture,"generated/split-rough.dds",{0,0,0,1},Json{}};
            p->layers[l].textures[2]=split_mask(l==0?32:64,l==0?224:160);
        }
        p->blender_mask.texture=split_mask(128,192); p->detail_mask.texture=split_mask(192,64);
        PbrUvProjection* uv[]={&p->layers[0].projection.uv,&p->layers[1].projection.uv,&p->blender_mask.projection.uv,&p->detail_mask.projection.uv};
        uv[owner]->coordinates=PbrUvSet::second; uv[owner]->source_channel=2;
        uv[owner]->offset.x=.5f; uv[owner]->address=clamp?PbrAddressMode::clamp:PbrAddressMode::wrap;
        // second .8125 + .5 wraps to .3125 (left); clamps to right.
        const auto r=record(root,"uv-owner-"+std::to_string(owner)+"-clamp-"+std::to_string(clamp),a,o);
        const double b=(owner==2 && clamp?192:128)/255.,d=(owner==3 && clamp?64:192)/255.;
        const double weight=blend_weight(b,d,1),r0=(owner==0 && clamp?224:32)/255.,r1=(owner==1 && clamp?160:64)/255.;
        numeric_close(r.normal_rough[c+3],r0+(r1-r0)*weight,1e-4);
        numeric_close(r.base_metal[c],.2+.6*weight,1e-4);
    }
    // Typed invalid inputs are rejected before D3D. All inactive dependencies
    // still have obligations; these tests do not omit the second layer.
    auto a=base; auto p=edit_layers(a);
    p->layers[1].projection.bindings[0]={LitBindingKind::texture,"generated/missing-second.dds",{0,0,0,1},Json{}};
    p->blender.mask_intensity=0; p->blender.channels={false,false,false,false,false};
    rejects([&]{render_lit_warp(a,o);},"invalid_lit_binding");
    a=base; p=edit_layers(a); p->detail_enabled=false; p->detail_mask.texture.reset();
    rejects([&]{render_lit_warp(a,o);},"invalid_lit_binding");
    a=base; p=edit_layers(a); p->layers[1].projection.uv.coordinates=PbrUvSet::second; p->layers[1].projection.uv.source_channel=3;
    auto empty=std::make_shared<LitVertexStreams>(*a.inputs[0].surface_streams); empty->uv2.clear(); a.inputs[0].surface_streams=empty;
    rejects([&]{render_lit_warp(a,o);},"invalid_lit_binding");
    a=base; a.inputs[0].material.normal_strength=.5f;
    rejects([&]{render_lit_warp(a,o);},"invalid_lit_binding");
    a=base; p=edit_layers(a); p->blender_mask.projection.purpose=ScalarMaskPurpose::global_detail;
    rejects([&]{render_lit_warp(a,o);},"invalid_lit_binding");
    a=base; p=edit_layers(a); p->layers[1].projection.uv.scale.x=std::numeric_limits<float>::infinity();
    rejects([&]{render_lit_warp(a,o);},"malformed_input");
    a=base; p=edit_layers(a); p->blender.vertex_channel=static_cast<MaskColorChannel>(99);
    rejects([&]{render_lit_warp(a,o);},"invalid_lit_binding");
    a=base; p=edit_layers(a); p->blender.normal_mode=static_cast<TwoLayerNormalMode>(99);
    rejects([&]{render_lit_warp(a,o);},"invalid_lit_binding");
    a=base; p=edit_layers(a); p->layers[1].projection.uv.address=static_cast<PbrAddressMode>(99);
    rejects([&]{render_lit_warp(a,o);},"invalid_lit_binding");
    a=base; p=edit_layers(a); p->layers[1].projection.uv.source_channel=2;
    rejects([&]{render_lit_warp(a,o);},"invalid_lit_binding");
    a=base; p=edit_layers(a); p->detail_mask.texture=map(TextureFormat::Bc5Snorm,1,1);
    rejects([&]{render_lit_warp(a,o);},"unsupported_format");
    a=base; p=edit_layers(a); auto broken=map(TextureFormat::Bc4Unorm,128); broken->mips[0].row_pitch=1;
    p->detail_mask.texture=broken; p->detail_enabled=false;
    rejects([&]{render_lit_warp(a,o);},"malformed_input");
    a=base; auto partial=std::make_shared<LitVertexStreams>(*a.inputs[0].surface_streams); partial->rgba8.pop_back(); a.inputs[0].surface_streams=partial;
    rejects([&]{render_lit_warp(a,o);},"invalid_lit_binding");
    for(size_t k=0;k<4;++k) {
        auto settings=o; std::optional<float>* values[]={&settings.overrides.normal_strength,&settings.overrides.roughness,&settings.overrides.metalness,&settings.overrides.occlusion};
        *values[k]=.5f; rejects([&]{render_lit_warp(base,settings);},"unsupported_feature");
    }
    rejects([&]{render_warp(base.base,o.frame);},"unsupported_feature");
    auto tight=o; tight.limits.max_upload_bytes=4*20+4*28+6*4+4*4+4*8+16+352+80+704-1;
    rejects([&]{render_lit_warp(base,tight);},"resource_limit");
    // Genuine sampled degeneracy: opposing signed BC5 XY, Z=0, exactly w=.5.
    // No CPU constant-only stand-in. Neither raw input is itself degenerate.
    a=base; p=edit_layers(a); bind_layer_normal(*p,0,127,0,1); bind_layer_normal(*p,1,-127,0,1);
    p->blender.normal_mode=TwoLayerNormalMode::normalized_lerp; p->blender.use_vertex_mask=false; p->blender.use_detail_mask=false;
    p->blender_mask.texture.reset(); p->blender_mask.projection.kind=ScalarMaskKind::authored_constant;
    p->blender_mask.projection.logical_path.clear(); p->blender_mask.projection.linear_r=.5f;
    rejects([&]{geometry(a,o);},"invalid_two_layer_normal");
    // Immutable assets remain alive while views borrow; mixed new->old cleanup
    // is checked by an exact legacy overwrite of the same-depth geometry.
    auto legacy=plane(); auto mixed=legacy;
    mixed.base.surfaces.push_back(base.base.surfaces[0]); mixed.inputs.push_back(base.inputs[0]);
    mixed.base.surfaces.push_back(legacy.base.surfaces[0]); mixed.inputs.push_back(legacy.inputs[0]);
    const auto mixed_result=record(root,"legacy-two-legacy",mixed,o),old=record(root,"legacy-only",legacy,o);
    require(mixed_result.lit.linear_hdr==old.lit.linear_hdr && mixed_result.lit.display.rgba==old.lit.display.rgba &&
        mixed_result.base_metal==old.base_metal && mixed_result.normal_rough==old.normal_rough && mixed_result.ao_coverage==old.ao_coverage,
        "new-to-old SRV/sampler/stream leakage");
    // A malformed second draw cannot publish a first-draw partial result.
    auto bad_second=mixed; auto bad_layers=std::make_shared<OpaqueTwoLayerInputs>(*bad_second.inputs[1].two_layer);
    bad_layers->detail_mask.texture.reset(); bad_second.inputs[1].two_layer=bad_layers;
    rejects([&]{geometry(bad_second,o);},"invalid_lit_binding");
    json(root/"negative-cases.json",Json::Object{{"bad_second_zero_weight","invalid_lit_binding"},
        {"inactive_missing_detail","invalid_lit_binding"},{"missing_uv2","invalid_lit_binding"},
        {"sampled_opposing_bc5","invalid_two_layer_normal"},{"all_negative_assertions_completed",true}});
    independent_vectors(root,o);
}
}
int main(int argc,char** argv) {
    try {
        require(argc==2 || (argc==3 && std::string(argv[2])=="--capture-uv03"),
            "usage: bgs_scene_two_layer_render_tests <new-owned-absolute-output-directory> [--capture-uv03]");
        OwnedOutput output(checked_root(std::filesystem::path(argv[1])));
        try {
        run_two_layer_cases(output.staging_path());
        if(argc==3) independent_uv_probes03(output.staging_path(),options());
        json(output.staging_path()/"summary.json",Json::Object{{"ok",true},
            {"uv03_capture_requested",argc==3},{"uv03_numerical_acceptance",false},
            {"scope","synthetic typed GPU mechanism; not real-asset or independent-reference acceptance"}});
        output.publish(); std::cout<<"PASS two-layer renderer cases\n"; return 0;
        } catch(const Error& e) {
            json(output.staging_path()/"failure.json",Json::Object{{"ok",false},{"code",e.code()},
                {"message",e.what()},{"context",e.context()},{"scope","test diagnostics; not a successful product render"}});
            output.publish(); throw;
        } catch(const std::exception& e) {
            json(output.staging_path()/"failure.json",Json::Object{{"ok",false},{"message",e.what()},
                {"scope","test diagnostics; not a successful product render"}});
            output.publish(); throw;
        }
    } catch(const Error& e) {std::cerr<<e.code()<<": "<<e.what()<<" "<<e.context().dump()<<"\n"; return 1;}
    catch(const std::exception& e) {std::cerr<<e.what()<<"\n"; return 1;}
}
#else
int main() {std::cerr<<"Windows-only two-layer GPU tests; no filesystem effects\n"; return 1;}
#endif
