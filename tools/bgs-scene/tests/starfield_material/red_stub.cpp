#include "bgs_scene/starfield_material.hpp"
namespace bgs::scene {
Json inspect_starfield_material(const FileData&,std::string_view) {
    throw Error("not_implemented","counterfactual: no native CDB material inspection");
}
}
