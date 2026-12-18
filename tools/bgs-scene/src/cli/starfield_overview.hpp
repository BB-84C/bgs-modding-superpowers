#pragma once
#include "bgs_scene/diagnostic_scene.hpp"
#include "bgs_scene/starfield_mesh.hpp"

namespace bgs::scene {
// Metadata-only when the external meshes are not yet frozen. Keep the NIF's
// transformed BSGeometry bounds even when a particular material/UV cannot draw.
// This is an explicit map preview, never a change to ordinary diagnostic rules.
inline Json overview_proxy_models(ResourceProvider& provider,
                                  std::span<const DiagnosticModelSpec> models) {
    Json rows = Json::array();
    size_t faces_left = 32000;
    size_t shapes_left = 8192;
    for (const auto& model : models) {
        Json result = Json::Object{{"id", model.id}};
        try {
            auto nif = provider.read(model.logical_nif);
            auto binding = read_starfield_diagnostic_binding(*nif, model.root_block, true);
            Json shapes = Json::array();
            if (binding.geometries.size() > shapes_left)
                throw Error("resource_limit", "Overview batch contains too many shape bounds");
            shapes_left -= binding.geometries.size();
            // Keep each model's result independent of its neighbours in a
            // batched map read. The batch-wide cap still applies to CLI callers.
            size_t model_faces_left = 8192;
            for (auto& geometry : binding.geometries) {
                const auto& m = geometry.serialized_transform.m;
                Json shape = Json::Object{{"matrix",Json::Array(m.begin(),m.end())},
                    {"block",geometry.block}, {"bounds",geometry.source_facts["bound_center_half_extent"]}};
                for (int slot=3; slot>=0; --slot) {
                    const auto& preview = geometry.mesh_slots[static_cast<size_t>(slot)];
                    if (!preview.present) continue;
                    const auto& logical = preview.logical_mesh;
                    const auto faces = preview.index_count/3;
                    // Oversize leaves are intentionally represented by their authored
                    // oriented bounds, not by a partial triangle or a guessed scale.
                    if (!faces || faces > 1024 || faces > faces_left || faces > model_faces_left || preview.vertex_count > 3072) break;
                    model_faces_left -= faces;
                    shape["mesh"] = logical;
                    shape["slot"] = slot;
                    try {
                        const auto mesh = read_starfield_mesh(*provider.read(logical));
                        if (mesh.indices.size()!=preview.index_count || mesh.vertices.size()!=preview.vertex_count)
                            throw Error("geometry_count_mismatch", "Overview NIF slot and mesh differ");
                        Json positions = Json::array();
                        for (const auto& vertex:mesh.vertices) {
                            const auto& p=vertex.position;
                            positions.push_back(Json::Array{p.x,p.y,p.z});
                        }
                        shape["positions"] = std::move(positions);
                        shape["indices"] = Json::Array(mesh.indices.begin(),mesh.indices.end());
                        faces_left -= faces;
                    } catch (const Error& e) {
                        shape["degradation"] = e.code();
                    }
                    break;
                }
                shapes.push_back(std::move(shape));
            }
            result["shapes"] = std::move(shapes);
        } catch (const Error& e) {
            result["error"] = e.code();
        }
        rows.push_back(std::move(result));
    }
    return Json::Object{{"schema","bgs-scene-map-models/v1"},{"models",std::move(rows)},
                        {"coordinates","nif-local-root-once"},{"graphics_device_created",false}};
}
} // namespace bgs::scene
