#include "bgs_scene/lit_asset.hpp"

namespace bgs::scene {
void validate_lit_object_limits(const LitObjectLimits& limits) {
    if(!limits.max_surfaces||limits.max_surfaces>4096||!limits.max_input_bytes||!limits.max_geometry_bytes)
        throw Error("invalid_arguments","Lit object limits require 1..4096 surfaces and positive input/geometry byte caps",
            Json::Object{{"max_surfaces",limits.max_surfaces},{"max_input_bytes",limits.max_input_bytes},
                {"max_geometry_bytes",limits.max_geometry_bytes}});
}
} // namespace bgs::scene
