// Actual scene/object/assembly/views/JSON pipeline, same isolated module doubles.
// E2: sources for two_layer_assembly_tests PLUS lit_scene.cpp/views/json.cpp;
// link core, instances, lit_scene_request, lit_object_limits. Do not compile
// lit_scene_tests.cpp or separately compile the included assembly driver.
#define BGS_TWO_LAYER_ASSEMBLY_NO_MAIN
#include "two_layer_assembly_tests.cpp"
#include "bgs_scene/lit_scene.hpp"

namespace {
void scene_projection(bool reject_second_model=false);
void expect_chronology_rejection(const std::function<void()>& action,const char* message) {
    const auto decoded=roles.size();
    try {action();}
    catch(const std::runtime_error& e) {
        check(std::string_view(e.what())==message,"wrong chronology rejection");
        check(roles.size()==decoded,"chronology rejection must precede DDS decode");return;
    }
    throw std::runtime_error("invalid object chronology accepted");
}
void run_object_chronology_controls() {
    const auto cdb=file("materials/chronology.cdb");auto p=two_fixture();
    const auto first=p.files.at("meshes/object.nif");const auto second=file("meshes/second.nif");
    const auto mesh=p.files.at("geometries/part0.mesh"),dds=p.files.at(two_files[0]);
    // Default single-object driver must still reject a lifetime second batch.
    batches=2;
    expect_chronology_rejection([&]{(void)read_lit_dds(*dds,LitRole::color);},"DDS decode before single batch projection");
    p=two_fixture();scene_projection();
    StarfieldLitMaterialRequest request;request.context.vertex_count=3;
    request.context.color_count=request.context.uv2_count=3;
    const std::array<StarfieldLitMaterialRequest,1> requests{request};
    (void)read_starfield_diagnostic_binding(*first,2);
    expect_chronology_rejection([&]{(void)read_lit_dds(*dds,LitRole::color);},"DDS requires this object's completed projection");
    expect_chronology_rejection([&]{(void)project_starfield_object_surface_materials(*cdb,requests);},"object projection must follow every current-object mesh decode");
    p=two_fixture();scene_projection();
    (void)read_starfield_diagnostic_binding(*first,2);(void)read_starfield_surface_mesh(*mesh);
    (void)project_starfield_object_surface_materials(*cdb,requests);(void)read_lit_dds(*dds,LitRole::color);
    // Starting another NIF must invalidate the previous object's success proof.
    (void)read_starfield_diagnostic_binding(*second,2);(void)read_starfield_surface_mesh(*mesh);
    expect_chronology_rejection([&]{(void)read_lit_dds(*dds,LitRole::color);},"DDS requires this object's completed projection");
    (void)project_starfield_object_surface_materials(*cdb,requests);(void)read_lit_dds(*dds,LitRole::color);
    check(batches==2&&mesh_decodes==2&&roles.size()==2,"local proof must preserve lifetime counters");
    expect_chronology_rejection([&]{(void)project_starfield_object_surface_materials(*cdb,requests);},"only one projection invocation per object");
    expect_chronology_rejection([&]{(void)read_lit_dds(*dds,LitRole::color);},"DDS requires this object's completed projection");
    p=two_fixture();scene_projection(true);
    (void)read_starfield_diagnostic_binding(*first,2);(void)read_starfield_surface_mesh(*mesh);
    (void)project_starfield_object_surface_materials(*cdb,requests);
    (void)read_starfield_diagnostic_binding(*second,2);(void)read_starfield_surface_mesh(*mesh);
    expect_chronology_rejection([&]{(void)project_starfield_object_surface_materials(*cdb,requests);},"second model material rejected");
    expect_chronology_rejection([&]{(void)read_lit_dds(*dds,LitRole::color);},"DDS requires this object's completed projection");
    p=two_fixture();scene_projection();
    (void)read_starfield_diagnostic_binding(*first,2);(void)read_starfield_surface_mesh(*mesh);
    (void)project_starfield_object_surface_materials(*cdb,requests);
    // A mesh decode after projection invalidates the exact completion snapshot.
    (void)read_starfield_surface_mesh(*mesh);
    expect_chronology_rejection([&]{(void)read_lit_dds(*dds,LitRole::color);},"DDS requires this object's completed projection");
    // Even re-entering the same FileData pointer is a new object generation.
    (void)read_starfield_diagnostic_binding(*first,2);(void)read_starfield_surface_mesh(*mesh);
    expect_chronology_rejection([&]{(void)read_lit_dds(*dds,LitRole::color);},"DDS requires this object's completed projection");
    // Reset must restore the original strict single-object mode.
    p=two_fixture();check(!per_object_projection_proof&&object_dds_observations.empty(),"fixture reset leaked scene proof mode");
}
void scene_projection(bool reject_second_model) {
    per_object_projection_proof=true;
    surface_batch_fixture=[reject_second_model](const FileData& cdb,std::span<const StarfieldLitMaterialRequest> requests) {
        ++batches;check(mesh_decodes==batches,"one actual mesh decode before each model batch");
        if(reject_second_model&&batches==2)throw Error("unsupported_starfield_lit_material","second model material rejected",Json::Object{{"request_ordinal",0}});
        std::vector<StarfieldSurfaceProjection> result;
        for(const auto& request:requests) {
            check(request.context.color_count==3&&request.context.uv2_count==3,"typed model stream context");
            result.emplace_back(projected_two(cdb));
        }
        return result;
    };
}
void run_two_layer_scene_controls() {
    const auto cdb=file("materials/scene-two.cdb");auto p=two_fixture();scene_projection();
    const std::vector<LitModelSpec> aliases{{"model","meshes/object.nif",2},{"alias","MESHES/OBJECT.NIF",2}};
    Mat4 moved;moved.m[3]=10;
    const std::vector<LitInstanceSpec> instances{{"first","model",{}},{"moved","alias",moved}};
    auto scene=load_starfield_lit_scene(p,*cdb,aliases,instances);
    check(scene.models[0].asset==scene.models[1].asset&&scene.object_loads==1&&batches==1,"scene aliases must share one immutable source asset");
    check(scene.unique_geometry_bytes==192&&scene.unique_input_bytes==10&&scene.provider_reads==9,"unique geometry includes saved streams once, CDB/input bytes once");
    const auto views=lit_scene_draw_views(scene);
    check(views.size()==2&&views[0].surface==views[1].surface&&views[0].inputs==views[1].inputs,"draws borrow, no instance geometry/stream/material copies");
    check(views[0].inputs->surface_streams.get()==views[1].inputs->surface_streams.get(),"immutable streams shared through source");
    check(views[0].world.m[3]==0&&views[1].world.m[3]==10,"serialized root must compose exactly once");
    check(scene.preview_bounds.min.x==0&&scene.preview_bounds.max.x==11,"scene bounds use complete transformed source vertices");
    const auto serialized=lit_scene_to_json(scene).dump();
    check(serialized.find("\"two_layer\":")!=std::string::npos&&serialized.find("\"rgba8_count\":3")!=std::string::npos,"actual scene JSON must retain source arm and streams");
    auto a=scene.models[0].asset;scene=LitScene{};
    check(a->inputs[0].surface_streams->rgba8[0][0]==201&&a->inputs[0].two_layer->blender_mask.texture->file,
        "source shared ownership survives scene move/destruction");
    auto distinct=two_fixture();distinct.files["meshes/second.nif"]=file("meshes/second.nif");scene_projection();
    const std::vector<LitModelSpec> models{{"a","meshes/object.nif",2},{"b","meshes/second.nif",2}};
    const std::vector<LitInstanceSpec> placed{{"ia","a",{}},{"ib","b",moved}};
    const auto two=load_starfield_lit_scene(distinct,*cdb,models,placed);
    check(two.object_loads==2&&two.models[0].asset!=two.models[1].asset&&two.unique_geometry_bytes==384,
        "different NIF source assets retain and charge their own streams");
    check(two.unique_input_bytes==11&&two.provider_reads==10,"two models share mesh/DDS physical IO but not their NIF identity");
    check(diagnostic_reads==2&&mesh_decodes==2&&batches==2&&roles.size()==10&&object_dds_observations.size()==10,
        "two source objects each decode their mesh, project once and decode five local PBR textures");
    for(size_t i=0;i<object_dds_observations.size();++i) {
        const auto& observed=object_dds_observations[i];const unsigned ordinal=i<5?1:2;
        const auto expected=distinct.files.at(ordinal==1?"meshes/object.nif":"meshes/second.nif");
        check(observed.nif==expected.get()&&observed.object_ordinal==ordinal&&
            observed.mesh_decodes==ordinal&&observed.batches==ordinal,
            "every PBR DDS decode must have its own NIF identity and mesh/projection chronology");
    }
    auto bad=two_fixture();bad.files["meshes/second.nif"]=file("meshes/second.nif");scene_projection(true);bool returned=false;
    const auto failure=error("unsupported_starfield_lit_material",[&]{(void)load_starfield_lit_scene(bad,*cdb,models,placed);returned=true;},"model-load").dump();
    check(!returned&&failure.find("\"model_index\":1")!=std::string::npos,"bad second model cannot return first prefix");
    auto cap=two_fixture();scene_projection();LitSceneLimits limits;limits.max_unique_geometry_bytes=191;
    error("resource_limit",[&]{load_starfield_lit_scene(cap,*cdb,aliases,instances,limits);},"model-load");
    check(cap.reads.size()==9,"scene aggregate budget failure may follow complete source qualification, not fictitious zero IO");
}
}
int main() {
    try {run_object_chronology_controls();run_two_layer_scene_controls();std::cout<<"PASS "<<checks<<" typed two-layer scene ownership controls\n";return 0;}
    catch(const std::exception& e){std::cerr<<"FAIL two-layer scene: "<<e.what()<<'\n';return 1;}
}
