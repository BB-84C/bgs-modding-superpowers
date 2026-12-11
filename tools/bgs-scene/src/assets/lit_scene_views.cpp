#include "bgs_scene/lit_export_view.hpp"
#include <cmath>
#include <map>
#include <set>

namespace bgs::scene {
namespace {
void validate_world(const Mat4& world,std::string_view field) {
    const auto& m=world.m;
    for(float f:m)if(!std::isfinite(f))
        throw Error("malformed_input","Lit scene transforms must be finite",Json::Object{{"field",field}});
    if(m[12]!=0||m[13]!=0||m[14]!=0||m[15]!=1)
        throw Error("malformed_input","Lit scene transforms must be affine",Json::Object{{"field",field}});
    // Same placement policy as instances.cpp: widen before products, no epsilon.
    const double det=double(m[0])*(double(m[5])*m[10]-double(m[6])*m[9])
        -double(m[1])*(double(m[4])*m[10]-double(m[6])*m[8])
        +double(m[2])*(double(m[4])*m[9]-double(m[5])*m[8]);
    if(!std::isfinite(det)||det<=0)
        throw Error("malformed_input","Lit scene transforms require a finite positive determinant",
            Json::Object{{"field",field}});
}
Json draw_context(const LitScene& scene,size_t flat,const LitSceneDrawSource& d) {
    Json result=Json::Object{{"flat_ordinal",flat},{"model_index",d.model_index},
        {"instance_index",d.instance_index},{"source_surface_index",d.source_surface_index}};
    if(d.model_index<scene.models.size()) {
        const auto& m=scene.models[d.model_index];
        result["model_id"]=m.spec.id;result["logical_nif"]=m.spec.logical_nif;
        result["root_block"]=m.spec.root_block;
        if(m.asset&&d.source_surface_index<m.asset->base.surfaces.size())
            result["geometry_block"]=m.asset->base.surfaces[d.source_surface_index].block_index;
    }
    if(d.instance_index<scene.instances.size())result["instance_id"]=scene.instances[d.instance_index].id;
    return result;
}
}

void detail::validate_export_placed_asset(const LitAsset& asset,const Mat4& placement) {
    // Native data may be finite in NIF space but fail after this model's
    // placement. Reject that model before adding its draws to the scene.
    for(const auto& surface:asset.base.surfaces) {
        validate_world(surface.world,"source.world");
        const auto world=multiply(placement,surface.world);
        validate_world(world,"effective.world");
        for(const auto& vertex:surface.vertices)(void)transform_point(world,vertex.position);
    }
}
std::vector<LitDrawView> lit_scene_draw_views(const LitScene& scene) {
    if(scene.models.size()>scene.limits.max_models||scene.instances.size()>scene.limits.max_instances)
        throw Error("resource_limit","Lit scene model or instance count exceeds effective limits");
    if(scene.draw_sources.size()>scene.limits.max_draws)
        throw Error("resource_limit","Lit scene draw mapping exceeds max_draws");
    // Attribute invalid indices and placement matrices to the actual draw before
    // request-wide validation (which also checks unused/duplicate caller IDs).
    for(size_t flat=0;flat<scene.draw_sources.size();++flat) {
        const auto& d=scene.draw_sources[flat];
        try {
            if(d.model_index>=scene.models.size()||d.instance_index>=scene.instances.size())
                throw Error("malformed_input","Lit scene draw model or instance index is out of range");
            validate_world(scene.instances[d.instance_index].transform,"instance.transform");
        } catch(const Error& e) {
            auto c=draw_context(scene,flat,d);c["cause"]=e.context();
            throw Error(e.code(),e.what(),std::move(c));
        }
    }
    // Revalidate public hand-built Scenes, not merely those made by the loader.
    // These are small request specs only; no CPU geometry/frames are copied.
    std::vector<LitModelSpec> specs;specs.reserve(scene.models.size());
    for(const auto& model:scene.models)specs.push_back(model.spec);
    try {validate_lit_scene_request(specs,scene.instances,scene.limits);}
    catch(const Error& e) {
        throw Error(e.code()=="resource_limit"?e.code():"malformed_input",e.what(),
            Json::Object{{"stage","scene-request"},{"cause",e.context()}});
    }
    // Resolve caller identity independently of the supplied draw indices.
    std::map<std::string_view,size_t,std::less<>> model_indices;
    for(size_t i=0;i<scene.models.size();++i)model_indices.emplace(scene.models[i].spec.id,i);
    std::vector<size_t> instance_models;instance_models.reserve(scene.instances.size());
    for(const auto& instance:scene.instances)instance_models.push_back(model_indices.at(instance.model_id));

    size_t expected_draws=0;
    std::map<const LitAsset*,std::pair<std::string,uint32_t>> validated;
    for(size_t mi=0;mi<scene.models.size();++mi) {
        const auto& model=scene.models[mi];
        try {
            if(!model.asset)throw Error("malformed_input","Lit scene model has no source asset");
            const auto& a=*model.asset;
            if(normalize_logical_path(model.spec.logical_nif)!=normalize_logical_path(a.base.nif.logical_path))
                throw Error("malformed_input","Lit scene model NIF disagrees with its source asset");
            const auto identity=std::make_pair(normalize_logical_path(model.spec.logical_nif),model.spec.root_block);
            const auto [seen,inserted]=validated.emplace(&a,identity);
            if(!inserted) {
                if(seen->second!=identity)
                    throw Error("malformed_input","Aliases of one immutable asset disagree on NIF/root selection");
                continue;
            }
            if(!a.base.unsupported_features.empty()) {
                auto features=Json::array();for(const auto& f:a.base.unsupported_features)features.push_back(f);
                throw Error("unsupported_feature","Lit scene source contains unsupported features",
                    Json::Object{{"unsupported_features",std::move(features)}});
            }
            if(a.base.surfaces.empty()||a.inputs.size()!=a.base.surfaces.size())
                throw Error("malformed_input","Lit scene source requires nonempty surfaces and one input per surface");
        } catch(const Error& e) {
            Json c=Json::Object{{"model_index",mi},{"model_id",model.spec.id},
                {"logical_nif",model.spec.logical_nif},{"root_block",model.spec.root_block}};
            for(size_t flat=0;flat<scene.draw_sources.size();++flat)if(scene.draw_sources[flat].model_index==mi) {
                c=draw_context(scene,flat,scene.draw_sources[flat]);break;
            }
            c["cause"]=e.context();throw Error(e.code(),e.what(),std::move(c));
        }
    }
    for(size_t mi:instance_models) {
        const auto n=scene.models[mi].asset->base.surfaces.size();
        if(n>scene.limits.max_draws-expected_draws)
            throw Error("resource_limit","Lit scene flattened surface count exceeds max_draws");
        expected_draws+=n;
    }
    if(expected_draws!=scene.draw_sources.size())
        throw Error("malformed_input","Lit scene draw mapping does not cover every instance source surface",
            Json::Object{{"expected_draws",expected_draws},{"actual_draws",scene.draw_sources.size()}});

    std::vector<LitDrawView> views;views.reserve(scene.draw_sources.size());
    std::set<std::pair<uint32_t,uint32_t>> seen;
    for(size_t flat=0;flat<scene.draw_sources.size();++flat) {
        const auto& d=scene.draw_sources[flat];
        try {
            if(d.model_index>=scene.models.size()||d.instance_index>=scene.instances.size())
                throw Error("malformed_input","Lit scene draw model or instance index is out of range");
            if(instance_models[d.instance_index]!=d.model_index)
                throw Error("malformed_input","Lit scene draw model index disagrees with the instance model ID");
            const auto& a=*scene.models[d.model_index].asset;
            if(d.source_surface_index>=a.base.surfaces.size())
                throw Error("malformed_input","Lit scene draw source surface index is out of range");
            if(!seen.emplace(d.instance_index,d.source_surface_index).second)
                throw Error("malformed_input","Lit scene draw mapping repeats an instance source surface");
            const auto& instance=scene.instances[d.instance_index];
            const auto& surface=a.base.surfaces[d.source_surface_index];
            const auto& input=a.inputs[d.source_surface_index];
            validate_world(surface.world,"source.world");
            const auto world=multiply(instance.transform,surface.world);
            validate_world(world,"effective.world");
            if(surface.vertices.empty()||surface.indices.empty()||surface.indices.size()%3||
                input.frames.size()!=surface.vertices.size())
                throw Error("malformed_input","Lit scene surface requires complete triangles and one frame per vertex");
            for(uint32_t index:surface.indices)if(index>=surface.vertices.size())
                throw Error("index_out_of_range","Lit scene triangle references a missing vertex");
            // Validate actual points before the loader uses these views for bounds
            // or a caller forwards them to the renderer. Cached bounds are not input.
            for(const auto& v:surface.vertices) {
                if(!std::isfinite(v.uv.x)||!std::isfinite(v.uv.y))
                    throw Error("malformed_input","Lit scene source UV is nonfinite");
                (void)transform_point(world,v.position);
            }
            views.push_back({&surface,&input,world});
        } catch(const Error& e) {
            auto c=draw_context(scene,flat,d);c["cause"]=e.context();
            throw Error(e.code(),e.what(),std::move(c));
        }
    }
    return views;
}
} // namespace bgs::scene
