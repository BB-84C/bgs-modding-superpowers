extends RefCounted
## Native BTOs use a distinct, sparse object footprint: rejected or absent finer
## BTOs never suppress coarser objects. Terrain has its own independent coverage.
const FO4 = preload("res://fo4_object_lod_import.gd")
const TES5 = preload("res://skyrim_object_lod_import.gd")
const Terrain = preload("res://lod_ring_layer.gd")
const Admit = preload("res://scene_json_admission.gd")
const TextureUpload = preload("res://scene_texture_upload.gd")
const SCHEMA := "bgs-scene-object-lod-layer/v1"
const SHADER := """shader_type spatial;
render_mode cull_disabled, unshaded;
uniform vec3 lod_sun_direction = vec3(0.42,0.79,0.44);
uniform vec3 lod_sun_color = vec3(1.0,0.97,0.90);
uniform bool snow_variant = false;
uniform bool use_authored_normals = false;
uniform bool tile_repeat = false;
uniform sampler2D tiled_color : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform bool bound_atlas_irradiance = false;
uniform sampler2D color_image : source_color, filter_linear_mipmap, repeat_disable;
uniform sampler2D owner_image : filter_nearest, repeat_disable;
uniform ivec2 min_cell;
uniform int object_level;
uniform bool use_color_image = true;
uniform bool alpha_capable = false;
uniform bool clip_enabled = false;
uniform int alpha_compare = 4;
uniform float alpha_threshold = 0.0;
varying vec2 world_xz;
void vertex() { world_xz = (MODEL_MATRIX * vec4(VERTEX,1.0)).xz; }
bool alpha_pass(float a) {
	if (alpha_compare == 0) return true;
	if (alpha_compare == 1) return a < alpha_threshold;
	if (alpha_compare == 2) return abs(a-alpha_threshold) < 0.001;
	if (alpha_compare == 3) return a <= alpha_threshold;
	if (alpha_compare == 4) return a > alpha_threshold;
	if (alpha_compare == 5) return abs(a-alpha_threshold) >= 0.001;
	if (alpha_compare == 6) return a >= alpha_threshold;
	return false;
}
void fragment() {
	ivec2 cell = ivec2(floor(vec2(world_xz.x, -world_xz.y) / 4096.0)) - min_cell;
	ivec2 extent = textureSize(owner_image,0);
	if (any(lessThan(cell,ivec2(0))) || any(greaterThanEqual(cell,extent))) discard;
	if (int(round(texelFetch(owner_image,cell,0).r*255.0)) != object_level) discard;
	vec4 texel = use_color_image ? (tile_repeat ? texture(tiled_color,UV) : texture(color_image,UV)) : vec4(0.34,0.34,0.30,1.0);
	if (alpha_capable && clip_enabled && !alpha_pass(texel.a)) discard;
	vec3 n_view = normalize(cross(dFdx(VERTEX), dFdy(VERTEX)));
	vec3 n = mat3(INV_VIEW_MATRIX) * (use_authored_normals ? normalize(NORMAL) : (dot(n_view, VIEW) < 0.0 ? -n_view : n_view));
	// Object packets have no vertex normals. Use the same directional light as
	// terrain, with a neutral diffuse floor instead of double-sided sky-only BRDF.
	float diffuse = clamp(0.25 + 0.75*dot(n,lod_sun_direction),0.0,1.0);
	vec3 base = texel.rgb;
	if (snow_variant) {
		// Approximate the separately named snow material: retain the atlas and
		// add a restrained upward-facing snow tint, not a runtime snow claim.
		base = mix(base, vec3(0.52,0.56,0.60),0.57*smoothstep(0.18,0.84,n.y));
	}
	vec3 irradiance = vec3(0.64) + 0.58*lod_sun_color*diffuse;
	if (bound_atlas_irradiance) {
		// Keep the preview's ambient/sun direction and tint, without applying
		// a second exposure boost to the authored FO4 diffuse atlas.
		irradiance /= max(1.0, max(irradiance.r, max(irradiance.g, irradiance.b)));
	}
	ALBEDO = base * irradiance;
}
"""


static func _inside(x: int, y: int, r: Array) -> bool:
	return x >= int(r[0]) and y >= int(r[1]) and x <= int(r[2]) and y <= int(r[3])


static func ownership(bounds: Array, near: Array, tiles: Array, resident: Dictionary = {}) -> Image:
	var origin := Vector2i(int(bounds[0]), int(bounds[1]))
	var extent := Vector2i(int(bounds[2])+1, int(bounds[3])+1)-origin
	var image := Image.create_empty(extent.x,extent.y,false,Image.FORMAT_R8)
	for row in tiles:
		var level := int(row.level)
		for y in range(int(row.y),int(row.y)+level):
			for x in range(int(row.x),int(row.x)+level):
				if _inside(x,y,bounds) and not _inside(x,y,near) and (resident.is_empty() or not resident.has("%d,%d" % [x,y])):
					var local := Vector2i(x,y)-origin
					var old := image.get_pixel(local.x,local.y).r
					if old == 0.0 or int(round(old*255.0)) > level:
						image.set_pixel(local.x,local.y,Color(float(level)/255.0,0,0))
	return image


# A stock MountainSlab BC1 chain stops at 2x2 while Godot's Image requires
# a complete chain for mipmapped upload. Keep every authored mip; add just 1x1.
static func _mountain_bc1(data: PackedByteArray) -> Image:
	if data.size()<136 or data.slice(0,4).get_string_from_ascii()!="DDS " or data.slice(84,88).get_string_from_ascii()!="DXT1":
		return null
	if data.decode_u32(4)!=124 or data.decode_u32(76)!=32 or data.decode_u32(112)!=0:
		return null
	var h := int(data.decode_u32(12))
	var w := int(data.decode_u32(16))
	if w!=h or w<4 or w>4096 or w&(w-1):
		return null
	var extent:=128
	var levels:=0
	var n:=w
	while n>=1:
		extent+=maxi(1,(n+3)>>2)*maxi(1,(n+3)>>2)*8
		levels+=1
		n>>=1
	if levels-1!=int(data.decode_u32(28)) or data.size()!=extent-8:
		return null
	var payload:=data.slice(128)
	payload.append_array(data.slice(data.size()-8))
	var image:=Image.create_from_data(w,h,true,Image.FORMAT_DXT1,payload)
	return image if image!=null and not image.is_empty() else null


# A generator can stop a BC7 chain at 8x8. Each smaller mip fits in one
# 16-byte block. Keep all declared levels intact and pad the missing tail only
# when it consists entirely of single-block levels (4x4, 2x2 and/or 1x1).
static func _short_bc7(data: PackedByteArray) -> Image:
	if data.size() < 164 or data.decode_u32(0) != 0x20534444 or data.decode_u32(84) != 0x30315844:
		return null # DDS / DX10
	if data.decode_u32(4) != 124 or data.decode_u32(76) != 32 or data.decode_u32(112) != 0:
		return null
	if data.decode_u32(128) not in [98,99] or data.decode_u32(132) != 3 or data.decode_u32(136) != 0 or data.decode_u32(140) != 1:
		return null # single BC7 UNORM or SRGB 2D surface, never a cube, volume or array
	var w := data.decode_u32(16)
	var h := data.decode_u32(12)
	var levels := data.decode_u32(28)
	if w < 8 or h != w or w > 8192 or (w & (w-1)) != 0 or levels < 2:
		return null
	var n := w
	var extent := 148
	var count := 0
	while n > 0:
		var blocks := maxi(1, (n+3) >> 2)
		extent += blocks * blocks * 16
		count += 1
		n >>= 1
	var missing := count - levels
	if missing < 1 or missing > 3 or data.size() != extent - missing * 16:
		return null
	var payload := data.slice(148)
	var last_block := data.slice(data.size()-16)
	for _i in missing:
		payload.append_array(last_block)
	return Image.create_from_data(w,h,true,Image.FORMAT_BPTC_RGBA,payload)


static func _pin(row: Variant, cap: int) -> PackedByteArray:
	if not row is Dictionary or not row.get("path") is String or not row.get("sha256") is String:
		return PackedByteArray()
	var file := FileAccess.open(row.path,FileAccess.READ)
	if file == null or file.get_length() != int(row.get("bytes",0)) or file.get_length() > cap:
		return PackedByteArray()
	var data := file.get_buffer(file.get_length())
	var ctx := HashingContext.new()
	ctx.start(HashingContext.HASH_SHA256)
	ctx.update(data)
	return data if ctx.finish().hex_encode() == row.sha256 else PackedByteArray()


static func attach(root: Node3D, bytes: PackedByteArray, stream_state: Dictionary = {}, streaming: bool = false) -> Dictionary:
	var parsed := Admit.new().admit(bytes,2097152)
	if not parsed.ok or not parsed.value is Dictionary or parsed.value.get("schema") != SCHEMA:
		return {"ok":false,"code":"object_lod_manifest"}
	var layer: Dictionary = parsed.value
	var bounds: Array = layer.bounds
	var near: Array = [1,1,0,0] if streaming else layer.near
	if bounds.size()!=4 or near.size()!=4 or int(bounds[2])-int(bounds[0]) not in range(0,256) or int(bounds[3])-int(bounds[1]) not in range(0,256):
		return {"ok":false,"code":"object_lod_extent"}
	if layer.tiles.size() > 192 or layer.textures.size() > 24:
		return {"ok":false,"code":"object_lod_manifest_budget"}
	var shader := Shader.new()
	shader.code = SHADER
	var gray := Image.create_empty(1,1,false,Image.FORMAT_RGBA8)
	gray.fill(Color(0.55,0.55,0.51,1.0))
	var fallback := ImageTexture.create_from_image(gray)
	var textures := {}
	var texture_gaps := {}
	var atlas_approximations := {}
	var alpha_atlases := {}
	for row in layer.tiles:
		# v1 jobs without the explicit alpha list are old frozen BTO jobs;
		# conservatively preserve alpha on their diffuse atlases.
		for key in row.get("alpha_atlas", row.atlas):
			alpha_atlases[key] = true
	for key in layer.textures:
		var row: Dictionary = layer.textures[key]
		# Generator atlases reach 85 MB (8192 square with mips); pin budget follows the
		# authored LOD atlas, while single packets keep their own 16 MiB cap.
		var data := _pin(row,134217728)
		var image := Image.new()
		var mountain := str(key).begins_with("textures/landscape/mountains/")
		if mountain:
			var recovered := _mountain_bc1(data)
			if recovered != null:
				image = recovered
				atlas_approximations[key] = "one absent 1x1 BC1 mip regenerated from the last authored block"
		if image.is_empty() and layer.game in ["skyrim-se-classic", "skyrim-ng"]:
			var bc7 := _short_bc7(data)
			if bc7 != null and not bc7.is_empty():
				image = bc7
				var added := 1 + image.get_mipmap_count() - data.decode_u32(28)
				atlas_approximations[key] = "%d missing BC7 mip(s) filled from the last authored block" % added
		if image.is_empty():
			if row.path.ends_with(".png"):
				image.load_png_from_buffer(data)
			else:
				image.load_dds_from_buffer(data)
		if not image.is_empty() and image.get_width() <= 8192 and image.get_height() <= 8192:
			var uploaded := TextureUpload.create(image, alpha_atlases.has(key) and not mountain)
			if uploaded != null:
				textures[key] = uploaded
		if not textures.has(key):
			texture_gaps[key] = true
	var accepted := []
	var nodes := []
	var skipped: Array = layer.skipped.duplicate()
	var stats := {}
	var triangles := 0
	var authored_parts := 0
	for row in layer.tiles:
		var level := int(row.level)
		if level not in [4,8,16,32] or int(row.x)%level != 0 or int(row.y)%level != 0:
			return {"ok":false,"code":"object_lod_tile_grid"}
		var packet := _pin(row.packet,16777216)
		var result: Dictionary
		if layer.game == "fallout4":
			var palette := {}
			for key in row.atlas:
				palette[key] = textures.get(key,fallback)
				if not textures.has(key): texture_gaps[key] = true
			# FO4's accepted stock tile matrices already include the world-grid translation.
			if row.command == "inspect-objects-partial":
				result = FO4.import_partial_objects(packet,layer.game,Vector3.ZERO,Vector3.ZERO,1.0,palette,shader)
			else:
				result = FO4.import_objects(packet,layer.game,Vector3.ZERO,Vector3.ZERO,1.0,palette,shader)
		elif row.command == "inspect-objects-partial":
			result = TES5.import_partial(packet,layer.game)
		else:
			result = TES5.import_objects(packet,layer.game,Vector3.ZERO,1.0)
		if not result.ok:
			skipped.append({"tile":row.tile,"reason":"import_refused","error":result.error})
			continue
		if result.parts.is_empty():
			continue
		accepted.append(row)
		var tier := str(level)
		if not stats.has(tier): stats[tier] = {"tiles":0,"parts":0,"triangles":0,"texture_gaps":[]}
		stats[tier].tiles += 1
		for part in result.parts:
			var material: ShaderMaterial
			var key: String
			if layer.game == "fallout4":
				material = part.material
				key = part.texture_key
			else:
				material = ShaderMaterial.new()
				material.shader = shader
				key = ""
				for atlas in result.get("texture_sets",[result.get("atlas",{})]):
					if int(atlas.get("texture_set_block",-1)) == int(part.texture_set_block): key = str(atlas.texture_keys[0])
				material.set_shader_parameter("color_image",textures.get(key,fallback))
				var tiled := key.begins_with("textures/landscape/mountains/")
				material.set_shader_parameter("tile_repeat",tiled)
				if tiled: material.set_shader_parameter("tiled_color",textures.get(key,fallback))
				material.set_shader_parameter("use_authored_normals",part.get("authored_normals",false))
				material.set_shader_parameter("alpha_capable",textures.has(key) and not tiled)
				material.set_shader_parameter("clip_enabled",textures.has(key) and not tiled)
				material.set_shader_parameter("alpha_threshold",0.45)
			if not textures.has(key):
				texture_gaps[key] = true
				if not stats[tier].texture_gaps.has(key): stats[tier].texture_gaps.append(key)
			else: authored_parts += 1
			var mesh: ArrayMesh = part.mesh
			var count := 0
			for surface in mesh.get_surface_count(): count += mesh.surface_get_array_index_len(surface)/3
			stats[tier].parts += 1
			stats[tier].triangles += count
			triangles += count
			material.set_shader_parameter("lod_sun_direction",Terrain.scene_sun_direction)
			material.set_shader_parameter("lod_sun_color",Terrain.scene_sun_color)
			material.set_shader_parameter("bound_atlas_irradiance", layer.game == "fallout4")
			material.set_shader_parameter("snow_variant", layer.game in ["skyrim-se-classic", "skyrim-ng"] and str(part.get("name", "")).to_lower().begins_with("objsnow"))
			nodes.append([mesh,material,level])
	var mask := ImageTexture.create_from_image(ownership(bounds,near,accepted))
	if streaming:
		stream_state.merge({"mask":mask,"tiles":accepted,"bounds":bounds,"near":near})
	var container := Node3D.new()
	container.name = "OBJECT_LOD"
	for item in nodes:
		var node := MeshInstance3D.new()
		node.mesh = item[0]
		node.material_override = item[1]
		item[1].set_shader_parameter("owner_image",mask)
		item[1].set_shader_parameter("min_cell",Vector2i(int(bounds[0]),int(bounds[1])))
		item[1].set_shader_parameter("object_level",item[2])
		node.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
		container.add_child(node)
	root.add_child(container)
	return {"ok":true,"tiles":accepted.size(),"levels":stats,"triangles":triangles,"parts":nodes.size(),
		"build_ms":layer.get("build_ms"),"packet_bytes":layer.get("packet_bytes"),"authored_atlas_parts":authored_parts,"texture_gaps":texture_gaps.keys(),"skipped":skipped,
		"omissions":accepted.reduce(func(t,row): return t+int(row.omitted),0),"atlas_approximations":atlas_approximations,
		"partial_tiles":accepted.filter(func(row): return row.command=="inspect-objects-partial" and int(row.get("level",0))>0).map(func(row): return {"tile":row.tile,"omitted_parts":row.get("approximations",[]),"dropped_triangles":row.get("dropped_triangles",0)})}


static func update_resident(state: Dictionary, resident: Dictionary) -> void:
	if not state.is_empty():
		state.mask.update(ownership(state.bounds,state.near,state.tiles,resident))
