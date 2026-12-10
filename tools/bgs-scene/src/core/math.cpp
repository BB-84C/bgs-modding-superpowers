#include "bgs_scene/asset.hpp"
#include <algorithm>
#include <cmath>

namespace bgs::scene {
namespace {
void finite(float value) {
    if (!std::isfinite(value)) throw Error("malformed_input", "Nonfinite transform or position");
}
void finite(Vec3 value) { finite(value.x); finite(value.y); finite(value.z); }
void finite(const Mat4& value) { for (auto x : value.m) finite(x); }
}
Mat4 identity_matrix() noexcept { return {}; }
Mat4 multiply(const Mat4& left, const Mat4& right) {
    finite(left); finite(right); Mat4 result; result.m.fill(0);
    for (size_t row = 0; row < 4; ++row) for (size_t col = 0; col < 4; ++col)
        for (size_t k = 0; k < 4; ++k) result.m[row*4+col] += left.m[row*4+k]*right.m[k*4+col];
    finite(result); return result;
}
Vec3 transform_point(const Mat4& matrix, Vec3 point) {
    finite(matrix); finite(point); const auto& m = matrix.m;
    const float w = m[12]*point.x + m[13]*point.y + m[14]*point.z + m[15];
    finite(w);
    if (w == 0) throw Error("malformed_input", "Zero homogeneous transform divisor");
    Vec3 result{(m[0]*point.x+m[1]*point.y+m[2]*point.z+m[3])/w,
        (m[4]*point.x+m[5]*point.y+m[6]*point.z+m[7])/w,
        (m[8]*point.x+m[9]*point.y+m[10]*point.z+m[11])/w};
    finite(result); return result;
}
Mat4 make_nif_transform(Vec3 translation, const std::array<float,9>& rotation, float uniform_scale) {
    finite(translation); finite(uniform_scale); Mat4 result;
    for (size_t row=0; row<3; ++row) for (size_t col=0; col<3; ++col) {
        finite(rotation[row*3+col]); result.m[row*4+col] = rotation[row*3+col]*uniform_scale;
    }
    result.m[3]=translation.x; result.m[7]=translation.y; result.m[11]=translation.z;
    finite(result); return result;
}
void expand_bounds(Aabb& bounds, Vec3 point) {
    finite(point);
    if (!bounds.valid) { bounds.min = bounds.max = point; bounds.valid=true; return; }
    finite(bounds.min); finite(bounds.max);
    bounds.min = {std::min(bounds.min.x,point.x),std::min(bounds.min.y,point.y),std::min(bounds.min.z,point.z)};
    bounds.max = {std::max(bounds.max.x,point.x),std::max(bounds.max.y,point.y),std::max(bounds.max.z,point.z)};
}
} // namespace bgs::scene
