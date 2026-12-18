extends RefCounted
## Shared world-space color for the high-altitude map view. BTR geometry and
## authored LAND/object placement still control visibility and depth.

const TEXEL_BU := 256.0
const COLOR_SHADER := """shader_type spatial;
render_mode cull_disabled, unshaded;
uniform sampler2D atlas : source_color, filter_linear_mipmap, repeat_disable;
uniform vec4 world_mapping;
varying vec2 world_xz;
void vertex() {
	world_xz = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xz;
}
void fragment() {
	ALBEDO = texture(atlas, (world_xz - world_mapping.xy) * world_mapping.zw).rgb;
}
"""


static func _edge_mask(image: Image, width: int, x0: int, y0: int, filled: Image) -> void:
	var w := image.get_width()
	var h := image.get_height()
	for y in h:
		for x in w:
			var d := mini(mini(x, w - x - 1), mini(y, h - y - 1))
			if d >= width or filled.get_pixel(x0+x, y0+y).a < 0.5:
				continue
			var color := image.get_pixel(x,y)
			color.a *= smoothstep(0.0, float(width), float(d))
			image.set_pixel(x,y,color)


static func attach(root: Node3D, bands: Array, pages: Dictionary) -> Dictionary:
	var cursor := Rect2()
	var started := false
	for band in bands:
		for name in band:
			var row: Dictionary = band[name]
			var b: Array = row.get("bounds", [])
			if b.size() != 4:
				continue
			var rect := Rect2(float(b[0]),float(b[2]),float(b[1])-float(b[0]),float(b[3])-float(b[2]))
			cursor = cursor.merge(rect) if started else rect
			started = true
	if not started:
		return {"ok":false,"code":"no_tiles"}
	var cols := ceili(cursor.size.x / TEXEL_BU)
	var rows := ceili(cursor.size.y / TEXEL_BU)
	if not cols in range(1,4097) or not rows in range(1,4097):
		return {"ok":false,"code":"atlas_extent","shape":[cols,rows]}
	var atlas := Image.create_empty(cols, rows, false, Image.FORMAT_RGBA8)
	var drawn := 0
	var missing := []
	for i in range(bands.size()-1,-1,-1):
		for name in bands[i]:
			var row: Dictionary = bands[i][name]
			var tex: Texture2D = pages.get(row.get("diffuse",""))
			var b: Array = row.get("bounds",[])
			if tex == null or b.size() != 4:
				missing.append(name)
				continue
			var image := tex.get_image()
			if image == null or (image.is_compressed() and image.decompress() != OK):
				missing.append(name)
				continue
			var x0 := roundi((float(b[0])-cursor.position.x)/TEXEL_BU)
			var y0 := roundi((float(b[2])-cursor.position.y)/TEXEL_BU)
			var x1 := roundi((float(b[1])-cursor.position.x)/TEXEL_BU)
			var y1 := roundi((float(b[3])-cursor.position.y)/TEXEL_BU)
			var size := Vector2i(x1-x0,y1-y0)
			if size.x <= 0 or size.y <= 0:
				continue
			# Diffuse page alpha is not terrain coverage (e.g. unused X8 in stock Skyrim).
			image.convert(Image.FORMAT_RGB8)
			image.resize(size.x,size.y,Image.INTERPOLATE_BILINEAR)
			image.convert(Image.FORMAT_RGBA8)
			if i < bands.size()-1:
				_edge_mask(image,clampi(roundi(float(mini(size.x,size.y))*0.16),4,32),x0,y0,atlas)
			atlas.blend_rect(image,Rect2i(Vector2i.ZERO,size),Vector2i(x0,y0))
			drawn += 1
	if drawn == 0:
		return {"ok":false,"code":"no_pages","missing":missing}
	atlas.generate_mipmaps()
	var shader := Shader.new()
	shader.code = COLOR_SHADER
	var material := ShaderMaterial.new()
	material.shader = shader
	material.set_shader_parameter("atlas",ImageTexture.create_from_image(atlas))
	material.set_shader_parameter("world_mapping",Vector4(cursor.position.x,cursor.position.y,1.0/(float(cols)*TEXEL_BU),1.0/(float(rows)*TEXEL_BU)))
	var surfaces := 0
	for child in root.get_children():
		if child is not MeshInstance3D or (not str(child.name).begins_with("NEAR_") and not str(child.name).begins_with("LOD4_")):
			continue
		child.material_override = material
		for skirt in child.get_children():
			if skirt is MeshInstance3D:
				skirt.material_override = material
		surfaces += 1
	return {"ok":true, "tiles_composited":drawn, "missing_pages":missing, "shape":[cols,rows], "terrain_surfaces":surfaces}
