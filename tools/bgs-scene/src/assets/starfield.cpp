#include "detail.hpp"
#include "bgs_scene/starfield_geometry.hpp"
#include "bgs_scene/starfield_material.hpp"
#include "bgs_scene/starfield_mesh.hpp"
#include <map>

namespace bgs::scene {
LoadedAsset load_starfield_geometry(ResourceProvider& provider,std::string_view logical_nif,
    const FileData& cdb,uint32_t geometry_block,uint32_t mesh_slot) {
    using namespace assets;
    const auto logical=normalize_logical_path(logical_nif);
    if(!logical.starts_with("meshes/")||!logical.ends_with(".nif"))
        throw Error("unsupported_format","Requires a meshes/... .nif logical path");
    if(mesh_slot>=4)throw Error("invalid_arguments","Mesh slot must be in [0,3]");
    LoadedAsset result;result.game="starfield";
    // Cache only bytes actually returned by the caller's provider. There are no
    // material/texture overrides, discovery or replacement/default-file paths.
    std::map<std::string,std::shared_ptr<const FileData>> files;
    auto required=[&](std::string_view name) {
        const auto path=normalize_logical_path(name);auto found=files.find(path);
        if(found!=files.end())return found->second;
        std::shared_ptr<const FileData> file;
        try{file=provider.read(path);}
        catch(const Error& e){throw Error(e.code(),e.what(),Json::Object{{"required_dependency",path},{"input",logical},{"detail",e.context()}});}
        if(!file)throw Error("missing_asset","Resource provider returned no file",Json::Object{{"required_dependency",path}});
        files.emplace(path,file);result.required_files.push_back(file->source);return file;
    };
    const auto nif=required(logical);result.nif=nif->source;
    auto binding=read_starfield_geometry_binding(*nif,geometry_block,mesh_slot);
    if(!binding.static_lighting_property)
        throw Error("unsupported_feature","Selected geometry did not establish the static BSLighting reset path");
    const auto& matrix=binding.nif_root_transform.m;
    for(float value:matrix)if(!std::isfinite(value))throw Error("malformed_input","Nonfinite NIF-root transform");
    const double determinant=double(matrix[0])*(double(matrix[5])*matrix[10]-double(matrix[6])*matrix[9])-
        double(matrix[1])*(double(matrix[4])*matrix[10]-double(matrix[6])*matrix[8])+
        double(matrix[2])*(double(matrix[4])*matrix[9]-double(matrix[5])*matrix[8]);
    if(!std::isfinite(determinant)||determinant<=0)
        throw Error("negative_determinant","Selected geometry requires a positive NIF-root determinant");
    const auto& slot=binding.mesh_slots.at(mesh_slot);
    if(!slot.present)throw Error("missing_geometry_slot","Selected mesh slot is absent");
    const auto mesh_file=required(slot.logical_mesh);
    auto mesh=read_starfield_mesh(*mesh_file);
    if(mesh.vertices.size()!=slot.vertex_count||mesh.indices.size()!=slot.index_count)
        throw Error("geometry_count_mismatch","NIF slot counts do not match the external mesh",
            Json::Object{{"geometry_block",geometry_block},{"mesh_slot",mesh_slot},
                {"declared_vertices",slot.vertex_count},{"actual_vertices",mesh.vertices.size()},
                {"declared_indices",slot.index_count},{"actual_indices",mesh.indices.size()}});
    const StarfieldBaseMapContext context{slot.vertex_count,mesh.uv1_count,mesh.uv2_count,mesh.color_count,
        binding.static_lighting_property};
    // The caller owns the one CDB allocation. Only a const reference crosses
    // this seam, and all projection decisions remain typed inside the module.
    auto projection=project_starfield_base_map(cdb,binding.logical_material,context);
    result.required_files.push_back(cdb.source);
    const auto diffuse_file=required(projection.material.diffuse_logical);
    auto diffuse=read_dds(diffuse_file); // A missing or invalid DDS never binds.
    projection.evidence["diffuse_binding_verified"]=true;
    projection.evidence["bound_diffuse_source"]=source_json(diffuse_file->source);
    projection.evidence["binding_authority"]="assembler successfully loaded and decoded the actual provider DDS; no replacement fallback";
    projection.material.metadata["diffuse_binding_verified"]=true;
    projection.material.metadata["bound_diffuse_source"]=source_json(diffuse_file->source);
    projection.material.metadata["binding_authority"]="assembler successfully loaded and decoded the actual provider DDS; no replacement fallback";
    Surface surface;surface.block_index=geometry_block;surface.name=binding.name;
    surface.world=binding.nif_root_transform;surface.vertices=std::move(mesh.vertices);surface.indices=std::move(mesh.indices);
    surface.material=std::move(projection.material);surface.diffuse=std::move(diffuse);
    surface.metadata=Json::Object{{"preview_expression","checked-reference-base-map-v1"},
        {"scene_scope","selected-geometry-only"},{"whole_weapon_claim",false},
        {"geometry_block",geometry_block},{"mesh_slot",mesh_slot},{"binding",starfield_geometry_binding_to_json(binding)},
        {"external_mesh",std::move(mesh.metadata)},{"base_map_projection",projection.evidence},
        {"typed_mesh_context",Json::Object{{"vertex_count",context.vertex_count},{"uv1_count",context.uv1_count},
            {"uv2_count",context.uv2_count},{"color_count",context.color_count},{"static_lighting_property",context.static_lighting_property}}}};
    auto probes=Json::array();
    for(const auto& vertex:surface.vertices) {
        expand_bounds(result.world_bounds,transform_point(surface.world,vertex.position));
        probes.push_back(sample_probe(*surface.diffuse,vertex.uv,surface.material));
    }
    surface.metadata["diffuse_cpu_probes"]=std::move(probes);
    result.surfaces.push_back(std::move(surface));
    result.unconsumed_features={"Other geometry blocks are inventoried but not selected or drawn",
        "Normal/roughness/metal/AO, full shading, lighting and PBR are not evaluated",
        "NIF-root coordinates are not REFR placement or validated game-world units"};
    result.metadata=Json::Object{{"mode","base-color-local-v1"},{"preview_expression","checked-reference-base-map-v1"},
        {"scene_scope","selected-geometry-only"},{"whole_weapon_claim",false},{"provider_scope",provider.scope()},
        {"binding",starfield_geometry_binding_to_json(binding)},{"base_map_projection",std::move(projection.evidence)},
        {"required_resource_policy","exact selected NIF + declared mesh + one explicit CDB + successfully bound diffuse DDS; no unused channel loads"},
        {"units","source NIF-root, not REFR placement or validated game-world units"},{"v_flip",false}};
    return result;
}
} // namespace bgs::scene
