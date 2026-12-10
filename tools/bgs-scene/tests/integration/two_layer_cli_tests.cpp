// Reuse the existing pure-memory CLI capture/acquisition/output/render harness.
// Its original main is not run here; it retains its separate regression target.
// Real CLI/parser, scene view/protection/JSON code; no wire IO, output or device.
#define main two_layer_unused_legacy_scene_cli_main
#include "lit_scene_cli_tests.cpp"
#undef main

namespace two_layer_cli_checks {
using namespace bgs::scene;

std::shared_ptr<const DdsTexture> memory_texture(const std::string& logical, TextureFormat format, bool srgb=false) {
    auto file=std::make_shared<FileData>();file->bytes={1,2,3,4};
    file->source={logical,path_from_utf8("memory-root/"+logical),file->bytes.size(),sha256(file->bytes)};
    auto texture=std::make_shared<DdsTexture>();texture->file=std::move(file);
    texture->width=texture->height=4;
    texture->format=format;texture->srgb_tagged=srgb;
    // Intentionally not a role-qualified DDS fixture. This target tests typed
    // pointer/provenance forwarding, not read_lit_dds or GPU payload validity.
    return texture;
}

LitScene memory_two_layer_scene() {
    auto scene=memory_scene();
    auto asset=std::make_shared<LitAsset>(*scene.models[1].asset);
    auto& input=asset->inputs[0];input=LitSurfaceInputs{};
    input.frames.resize(3,{{0,0,1},{1,0,0},1});
    auto layers=std::make_shared<OpaqueTwoLayerInputs>();
    for(size_t layer=0;layer<2;++layer) {
        auto& projection=layers->layers[layer].projection;
        projection.evidence=Json::Object{{"memory_layer",layer},{"actual_DDS_qualified",false}};
        for(size_t role=0;role<5;++role) {
            auto& binding=projection.bindings[role];
            binding.constant=role==1?std::array<float,4>{0,0,1,1}:
                std::array<float,4>{role==4?1.f:0.f,0,0,1};
        }
        projection.bindings[0].kind=LitBindingKind::authored_constant;
        projection.bindings[0].constant={layer?0.7f:0.2f,0.3f,0.1f,1};
        for(size_t role:{size_t(1),size_t(2)}) {
            auto& binding=projection.bindings[role];binding.kind=LitBindingKind::texture;
            binding.logical_path="textures/two-layer/layer"+std::to_string(layer)+
                (role==1?"-normal.dds":"-rough.dds");
            layers->layers[layer].textures[role]=memory_texture(binding.logical_path,
                role==1?TextureFormat::Bc5Snorm:TextureFormat::Bc4Unorm);
        }
    }
    auto& color=layers->layers[0].projection.bindings[0];
    color.kind=LitBindingKind::texture;color.logical_path="textures/two-layer/color.dds";
    layers->layers[0].textures[0]=memory_texture(color.logical_path,TextureFormat::Bc1,true);
    for(auto* mask:{&layers->blender_mask,&layers->detail_mask}) {
        mask->projection.purpose=mask==&layers->blender_mask?
            ScalarMaskPurpose::blender:ScalarMaskPurpose::global_detail;
        mask->projection.kind=ScalarMaskKind::texture;
        mask->projection.logical_path=mask==&layers->blender_mask?
            "textures/two-layer/blender.dds":"textures/two-layer/detail.dds";
        mask->texture=memory_texture(mask->projection.logical_path,TextureFormat::Bc4Unorm);
    }
    // The helper above creates BC4 storage only; the masks themselves retain
    // their distinct purpose and are never placed in a PBR/AO binding slot.
    layers->blender.use_vertex_mask=true;layers->blender.use_detail_mask=true;
    layers->detail_enabled=true;
    auto streams=std::make_shared<LitVertexStreams>();
    streams->rgba8={{{201,83,17,127}},{{201,83,17,127}},{{201,83,17,127}}};
    input.two_layer=std::move(layers);input.surface_streams=std::move(streams);
    asset->base.surfaces[0].material.root_template="reference-opaque-two-layer-v1";
    asset->base.surfaces[0].material.diffuse_logical.clear();
    asset->base.surfaces[0].diffuse.reset();
    scene.models[1].asset=std::move(asset);
    return scene;
}

std::vector<std::string> request(bool rendering) {
    auto args=valid(rendering);
    args.insert(args.end(),{"--model","B","meshes/b.nif","7",
        "--place","other","B","2","0","0","0","0","30","2"});
    return args;
}

LitScene protection_scene(const LitScene& source,std::shared_ptr<OpaqueTwoLayerInputs> layers) {
    auto scene=source;auto asset=std::make_shared<LitAsset>(*scene.models[1].asset);
    asset->inputs[0].two_layer=std::move(layers);scene.models[1].asset=std::move(asset);return scene;
}

std::shared_ptr<const DdsTexture> protection_texture(const std::string& name,size_t role) {
    auto texture=std::make_shared<DdsTexture>(*memory_texture("textures/protection/"+name,
        role==0?TextureFormat::Bc1:role==1?TextureFormat::Bc5Snorm:TextureFormat::Bc4Unorm,role==0));
    auto file=std::make_shared<FileData>(*texture->file);
    // Memory tokens only: deliberately outside provider.root and all required_files.
    // The existing SceneMemoryProvider/Output doubles never open or write them.
    file->source.physical_path=path_from_utf8("memory-layered-inputs/"+name);
    texture->file=std::move(file);return texture;
}

void protection_error(const LitScene& scene,const Json& context,const char* message,const std::string& label) {
    SceneMemoryProvider provider(path_from_utf8("memory-root"));FileData cdb;
    cdb.source.physical_path=path_from_utf8("memory-cdb/source.cdb");
    for(bool object:{false,true}) {
        bool caught=false;
        try {
            if(object)lit_protected_inputs(*scene.models[1].asset,provider,cdb);
            else lit_scene_protected_inputs(scene,provider,cdb);
        }catch(const Error& e) {
            caught=true;check(e.code()=="invalid_arguments",(label+": wrong protection error code").c_str());
            check(std::string(e.what())==message,(label+": wrong protection error message").c_str());
            check(e.context()==context,(label+": wrong layer/role or mask context").c_str());
        }
        check(caught,(label+": invalid sampler admitted").c_str());
    }
}

void two_layer_output_protection_checks() {
    using namespace scene_cli_test;
    auto full=memory_two_layer_scene();auto layers=std::make_shared<OpaqueTwoLayerInputs>(*full.models[1].asset->inputs[0].two_layer);
    std::vector<std::filesystem::path> actual;
    for(size_t layer=0;layer<2;++layer)for(size_t role=0;role<5;++role) {
        auto texture=protection_texture("layer"+std::to_string(layer)+"-role"+std::to_string(role)+".dds",role);
        layers->layers[layer].projection.bindings[role].kind=LitBindingKind::texture;
        layers->layers[layer].projection.bindings[role].logical_path=texture->file->source.logical_path;
        layers->layers[layer].textures[role]=texture;actual.push_back(texture->file->source.physical_path);
    }
    for(auto* mask:{&layers->blender_mask,&layers->detail_mask}) {
        mask->texture=protection_texture(mask==&layers->blender_mask?"blender.dds":"detail.dds",2);
        mask->projection.logical_path=mask->texture->file->source.logical_path;
        actual.push_back(mask->texture->file->source.physical_path);
    }
    // A zero-weight/disabled channel or detail gate must not erase its declared inputs.
    layers->blender.mask_intensity=0;layers->blender.use_vertex_mask=false;layers->blender.use_detail_mask=false;
    layers->blender.channels={false,false,false,false,false};layers->detail_enabled=false;
    full=protection_scene(full,layers);
    SceneMemoryProvider provider(path_from_utf8("memory-root"));FileData cdb;
    cdb.source.physical_path=path_from_utf8("memory-cdb/source.cdb");
    const auto scene_inputs=lit_scene_protected_inputs(full,provider,cdb);
    const auto object_inputs=lit_protected_inputs(*full.models[1].asset,provider,cdb);
    check(actual.size()==12,"all two-layer colour/normal/scalar/mask slots must be exercised");
    for(const auto& path:actual) {
        for(const auto& source:full.required_files)check(source.physical_path!=path,"test dependency leaked into scene required_files");
        for(const auto& source:full.models[1].asset->base.required_files)check(source.physical_path!=path,"test dependency leaked into asset required_files");
        check(std::count(scene_inputs.begin(),scene_inputs.end(),path)==1,"scene lost or duplicated nested physical input");
        check(std::count(object_inputs.begin(),object_inputs.end(),path)==1,"object lost or duplicated nested physical input");
    }
    fixture=full;reset();const auto staged=run(request(true));
    check(staged.status==2 && staged.text.find("test_scene_renderer")!=std::string::npos &&
          stages==1 && renders==1 && cleanups==1 && publications==0,"full sampler protection changed renderer sentinel boundary");
    for(const auto& path:actual)check(std::count(protected_paths.begin(),protected_paths.end(),path)==1,
          "nested input was not forwarded to OwnedOutput");
    auto duplicate=std::make_shared<OpaqueTwoLayerInputs>(*layers);
    duplicate->layers[1].textures[0]=duplicate->layers[0].textures[0];
    duplicate->layers[1].projection.bindings[0].logical_path=duplicate->layers[0].projection.bindings[0].logical_path;
    const auto shared=lit_scene_protected_inputs(protection_scene(full,duplicate),provider,cdb);
    check(std::count(shared.begin(),shared.end(),actual[0])==1,"shared nested file lost physical-path deduplication");
    for(size_t layer=0;layer<2;++layer)for(size_t role=0;role<5;++role) {
        const auto context=Json(Json::Object{{"layer_index",layer},{"role",role}});
        const auto label="layer"+std::to_string(layer)+" role"+std::to_string(role);
        for(const std::string mode:{"missing-texture","missing-file","empty-provenance","fabricated-constant","fabricated-default"}) {
            auto bad=std::make_shared<OpaqueTwoLayerInputs>(*layers);auto& sampler=bad->layers[layer];
            const char* message="Lit layered texture binding lacks its actual file";
            if(mode=="missing-texture")sampler.textures[role].reset();
            else if(mode=="fabricated-constant" || mode=="fabricated-default") {
                sampler.projection.bindings[role].kind=mode=="fabricated-constant"?LitBindingKind::authored_constant:LitBindingKind::reference_default;
                message="Constant layered binding must not have a fabricated texture";
            }else {
                auto texture=std::make_shared<DdsTexture>(*sampler.textures[role]);
                if(mode=="missing-file")texture->file.reset();
                else {auto file=std::make_shared<FileData>(*texture->file);file->source.physical_path.clear();texture->file=file;
                    message="Lit input lacks physical provenance";}
                sampler.textures[role]=texture;
            }
            protection_error(protection_scene(full,bad),context,message,label+" "+mode);
        }
        for(auto kind:{LitBindingKind::authored_constant,LitBindingKind::reference_default}) {
            auto constant=std::make_shared<OpaqueTwoLayerInputs>(*layers);constant->layers[layer].projection.bindings[role].kind=kind;
            constant->layers[layer].projection.bindings[role].logical_path.clear();constant->layers[layer].textures[role].reset();
            const auto paths=lit_scene_protected_inputs(protection_scene(full,constant),provider,cdb);
            check(std::find(paths.begin(),paths.end(),actual[layer*5+role])==paths.end(),"fileless layer invented a protected file");
        }
    }
    for(size_t which=0;which<2;++which) {
        const auto context=Json(Json::Object{{"mask",which==0?"blender":"global_detail"}});
        for(const std::string mode:{"missing-texture","missing-file","empty-provenance","fabricated-constant","fabricated-default"}) {
            auto bad=std::make_shared<OpaqueTwoLayerInputs>(*layers);auto& mask=which==0?bad->blender_mask:bad->detail_mask;
            const char* message="Lit layered texture binding lacks its actual file";
            if(mode=="missing-texture")mask.texture.reset();
            else if(mode=="fabricated-constant" || mode=="fabricated-default") {
                mask.projection.kind=mode=="fabricated-constant"?ScalarMaskKind::authored_constant:ScalarMaskKind::reference_one;
                message="Constant layered binding must not have a fabricated texture";}
            else {auto texture=std::make_shared<DdsTexture>(*mask.texture);
                if(mode=="missing-file")texture->file.reset();
                else {auto file=std::make_shared<FileData>(*texture->file);file->source.physical_path.clear();texture->file=file;message="Lit input lacks physical provenance";}
                mask.texture=texture;}
            const auto rejected=protection_scene(full,bad);
            protection_error(rejected,context,message,std::string(which==0?"blender ":"global_detail ")+mode);
            if(mode=="missing-file") {
                fixture=rejected;reset();const auto reply=run(request(true));
                check(reply.status==2 && reply.text.find("\"context\":"+context.dump())!=std::string::npos &&
                      stages==0 && renders==0 && cleanups==0 && publications==0,"mask failure escaped pre-stage contextual rejection");
            }
        }
        for(auto kind:{ScalarMaskKind::authored_constant,ScalarMaskKind::reference_one}) {
            auto constant=std::make_shared<OpaqueTwoLayerInputs>(*layers);auto& mask=which==0?constant->blender_mask:constant->detail_mask;
            mask.projection.kind=kind;mask.projection.logical_path.clear();mask.texture.reset();
            const auto paths=lit_scene_protected_inputs(protection_scene(full,constant),provider,cdb);
            check(std::find(paths.begin(),paths.end(),actual[10+which])==paths.end(),"fileless mask invented a protected file");
        }
    }
    // Original flat-arm checks and exact messages stay separate from the new arm.
    auto flat=memory_scene();auto asset=std::make_shared<LitAsset>(*flat.models[1].asset);
    asset->inputs[0].textures[1]=protection_texture("legacy-normal.dds",1);
    asset->inputs[0].material.bindings[1].kind=LitBindingKind::texture;flat.models[1].asset=asset;
    const auto legacy_paths=lit_scene_protected_inputs(flat,provider,cdb);
    check(std::find(legacy_paths.begin(),legacy_paths.end(),asset->inputs[0].textures[1]->file->source.physical_path)!=legacy_paths.end(),"legacy actual texture protection changed");
    asset->inputs[0].material.bindings[1].kind=LitBindingKind::authored_constant;
    protection_error(flat,Json::object(),"Constant lit binding must not have a fabricated texture","legacy fabricated constant");
    asset->inputs[0].material.bindings[1].kind=LitBindingKind::texture;asset->inputs[0].textures[1].reset();
    protection_error(flat,Json::object(),"Lit texture binding lacks its actual file","legacy missing texture");
    auto broken=std::make_shared<DdsTexture>();asset->inputs[0].textures[1]=broken;
    protection_error(flat,Json::object(),"Lit texture binding lacks its actual file","legacy missing file");
    broken->file=std::make_shared<FileData>();
    protection_error(flat,Json::object(),"Lit input lacks physical provenance","legacy empty provenance");
}

void run_checks() {
    using namespace scene_cli_test;
    const auto legacy=memory_scene();
    const auto legacy_json=lit_scene_to_json(legacy).dump();
    check(legacy_json.find("\"two_layer\"")==std::string::npos,"legacy JSON gained an empty new arm");
    fixture=memory_two_layer_scene();reset();
    const auto views=lit_scene_draw_views(fixture);
    check(views.size()==3 && !views[0].inputs->two_layer && views[1].inputs->two_layer &&
          !views[2].inputs->two_layer,"mixed draw views flattened or leaked the new arm");
    check(views[1].inputs==&fixture.models[1].asset->inputs[0],"new arm stopped borrowing immutable asset inputs");
    check(views[1].inputs->material.evidence==Json{} && !views[1].inputs->textures[0],
          "new arm mirrored Layer0 into the legacy prefix");
    const auto json=lit_scene_to_json(fixture).dump();
    check(json.find("\"two_layer\":{")!=std::string::npos &&
          json.find("textures/two-layer/detail.dds")!=std::string::npos,
          "actual serializer lost two-layer/mask data");
    const auto inspected=run(request(false));
    check(inspected.status==0 && inspected.text.find("\"scene\":"+json)!=std::string::npos,
          "CLI did not forward the complete typed two-layer scene");
    check(loads==1 && reads==1 && renders==0 && stages==0 && publications==0,
          "two-layer inspect created output/device or reacquired CDB");
    SceneMemoryProvider provider(path_from_utf8("memory-root"));FileData cdb;
    cdb.source.physical_path=path_from_utf8("memory-cdb/source.cdb");
    const auto protected_actual=lit_scene_protected_inputs(fixture,provider,cdb);
    const auto& layers=*fixture.models[1].asset->inputs[0].two_layer;
    size_t textures{};
    for(const auto& layer:layers.layers)for(const auto& texture:layer.textures)if(texture) {
        ++textures;check(std::find(protected_actual.begin(),protected_actual.end(),texture->file->source.physical_path)
            !=protected_actual.end(),"layer DDS outside required_files lost output protection");
    }
    for(const auto* mask:{&layers.blender_mask,&layers.detail_mask}) {
        ++textures;check(std::find(protected_actual.begin(),protected_actual.end(),mask->texture->file->source.physical_path)
            !=protected_actual.end(),"mask DDS outside required_files lost output protection");
    }
    check(textures==7,"memory forwarding fixture must contain seven distinct typed DDS references");
    reset();const auto render=run(request(true));
    check(render.status==2 && render.text.find("test_scene_renderer")!=std::string::npos &&
          renders==1 && stages==1 && cleanups==1 && publications==0,
          "render sentinel published a partial two-layer frame");
    reset();reject_model=true;const auto second=run(request(true));
    check(second.status==2 && second.text.find("test_model_rejected")!=std::string::npos &&
          renders==0 && stages==0 && publications==0,"bad second model published a subset");
    for(const char* flag:{"--shape-colour-overlay","--two-layer","--layer-mask","--gbuffer-view"}) {
        auto args=request(true);args.insert(args.end(),{flag,"1"});reject(args);
    }
    check(lit_scene_to_json(legacy).dump()==legacy_json,"new scene changed the old immutable source JSON");
}
} // namespace two_layer_cli_checks

int main() {
    try {
        two_layer_cli_checks::run_checks();
        two_layer_cli_checks::two_layer_output_protection_checks();
        std::cout<<"{\"ok\":true,\"two_layer_cli_checks\":"<<checks
            <<",\"typed_memory_doubles\":true,\"wire_IO\":false,\"DDS_role_qualified\":false,\"graphics_device_created\":false}\n";
        return 0;
    }catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
}
