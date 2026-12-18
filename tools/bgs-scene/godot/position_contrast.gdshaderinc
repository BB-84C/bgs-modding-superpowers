// Shared by each ordered PositionContrast stage. Callers provide 1.0 for
// disabled vertex/detail factors, and select the authored RGBA channel first.
// Reference and conformance vectors: docs/scene-package.md and
// docs/position-contrast-v1-vectors.json.
float bgs_position_contrast_weight(float blender_red, float vertex_factor, float detail_factor, vec3 position_contrast_intensity) {
	float r = blender_red * vertex_factor;
	r *= detail_factor;
	r *= position_contrast_intensity.z;
	float position = position_contrast_intensity.x;
	float c = max(position_contrast_intensity.y * min(position, 1.0 - position), 0.001);
	float q = (position - 0.5) * 3.17;
	float p = (q * q + 1.0) * q + 0.5;
	return clamp((r - (p - c)) / (2.0 * c), 0.0, 1.0);
}
