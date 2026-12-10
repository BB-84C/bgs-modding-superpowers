extends RefCounted
## Opt-in diagnostic mip policy, independent of land import, DDS and rendering.

static func _reject(code: String) -> Dictionary:
	return {"ok":false,"level":null,"span_pixels":null,"error":{"code":code}}

## `start` and `end` are the caller's two fixed world points spanning the
## texture's complete U width. They are not a clipped bounds or visibility test.
static func select_mip(camera: Variant, start: Variant, end: Variant, texture_size: Variant, available_mips: Variant) -> Dictionary:
	if typeof(camera)!=TYPE_OBJECT or not is_instance_valid(camera) or not camera is Camera3D:
		return _reject("camera_invalid")
	var cam: Camera3D = camera
	if not cam.is_inside_tree() or cam.get_viewport()==null: return _reject("camera_not_in_tree")
	var viewport_size := cam.get_viewport().get_visible_rect().size
	if not viewport_size.is_finite() or viewport_size.x<=0.0 or viewport_size.y<=0.0:
		return _reject("camera_invalid")
	if cam.projection!=Camera3D.PROJECTION_PERSPECTIVE and cam.projection!=Camera3D.PROJECTION_ORTHOGONAL:
		return _reject("projection_unsupported")
	if not is_finite(cam.near) or not is_finite(cam.far) or cam.near<=0.0 or cam.far<=cam.near:
		return _reject("camera_invalid")
	var is_perspective := cam.projection==Camera3D.PROJECTION_PERSPECTIVE
	if is_perspective:
		if not is_finite(cam.fov) or cam.fov<=0.0 or cam.fov>=180.0: return _reject("camera_invalid")
	elif not is_finite(cam.size) or cam.size<=0.0:
		return _reject("camera_invalid")
	if not start is Vector3 or not end is Vector3 or not start.is_finite() or not end.is_finite():
		return _reject("reference_invalid")
	if start==end: return _reject("reference_degenerate")
	if not texture_size is Vector2i or texture_size.x<=0 or texture_size.y<=0: return _reject("texture_size")
	var max_side: int = maxi(texture_size.x,texture_size.y)
	var possible := 1
	while max_side>1:
		max_side >>= 1
		possible+=1
	if not available_mips is int or available_mips<1 or available_mips>possible:
		return _reject("mip_count")
	var pose := cam.get_camera_transform()
	var det := pose.basis.determinant()
	if not pose.is_finite() or not is_finite(det) or absf(det)<1e-8: return _reject("camera_invalid")
	var inv := pose.affine_inverse()
	var p0: Vector3 = inv*start
	var p1: Vector3 = inv*end
	if not p0.is_finite() or not p1.is_finite(): return _reject("reference_invalid")
	var d0 := -p0.z
	var d1 := -p1.z
	# Depth along a straight segment is affine: both endpoints strictly beyond
	# the near plane is enough to rule out a crossing or a behind-camera pole.
	if d0<=cam.near or d1<=cam.near: return _reject("near_plane")
	var a := cam.unproject_position(start)
	var b := cam.unproject_position(end)
	if not a.is_finite() or not b.is_finite(): return _reject("reference_invalid")
	var dx := float(b.x)-float(a.x)
	var dy := float(b.y)-float(a.y)
	var span := sqrt(dx*dx+dy*dy)
	if not is_finite(span) or span<=0.0: return _reject("reference_degenerate")
	var footprint := float(texture_size.x)/span
	if not is_finite(footprint) or footprint<=0.0: return _reject("reference_invalid")
	# Equivalent to clamp(floor(log2(footprint)), 0, available_mips-1),
	# without logarithm rounding at an exactly representable power of two.
	var level := 0
	var threshold := 2.0
	while level<available_mips-1 and footprint>=threshold:
		level+=1
		threshold*=2.0
	return {"ok":true,"level":level,"span_pixels":span,"texels_per_pixel":footprint,"basis":"reference_u_segment_screen_distance",
		"projection":"perspective" if is_perspective else "orthographic","texture_size":texture_size,"available_mips":available_mips,
		"screen_start":a,"screen_end":b,"depths":[d0,d1],"viewport_size":viewport_size,"error":null}
