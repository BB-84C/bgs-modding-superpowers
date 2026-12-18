extends RefCounted
## Godot ImageTexture's compressed DXT1 path may sample it as RGB BC1 (observed
## on D3D12): index 3 of a punch-through block returns opaque black. Preserve the
## authored alpha before upload only when a material actually consumes it.

## Color texture whose authored alpha the material's declared test consumes, or
## "" when this material has no alpha source at all. Format/scope policy belongs
## to ``cutout_texture``; this is the shared binding/raster gate.
static func alpha_test_texture(material: Dictionary, textures: Dictionary) -> String:
	if str(material.get("kind", "")) != "single-layer-v1":
		return ""
	var raster: Dictionary = material.get("raster", {})
	if not (bool(raster.get("alpha_test", false)) or str(raster.get("blend_mode", "")) == "alpha_blend"):
		return ""
	var bindings: Array = material.get("bindings", [])
	if bindings.is_empty():
		return ""
	var binding: Dictionary = bindings[0]
	if str(binding.get("kind", "")) != "texture":
		return ""
	return str(binding.get("texture_id", ""))


## Texture the runtime should trim with the authored-alpha cutout, or "" when the
## material keeps its accepted opaque/blended path.
static func cutout_texture(material: Dictionary, _logical_material: String, textures: Dictionary) -> String:
	# BC1 blend also needs alpha uploaded, but blend alone must never request discard.
	if not material.get("raster", {}).get("alpha_test", false):
		return ""
	var texture_id := alpha_test_texture(material, textures)
	var format := str(textures.get(texture_id, {}).get("image_format", ""))
	return texture_id if format in ["DXT1", "DXT5"] else ""


static func prepare(image: Image, needs_alpha: bool) -> Image:
	if image == null or image.is_empty():
		return null
	if not needs_alpha or image.get_format() != Image.FORMAT_DXT1:
		return image
	var decoded := image.duplicate()
	if decoded.decompress() != OK or decoded.get_format() != Image.FORMAT_RGBA8:
		return null
	return decoded


static func create(image: Image, needs_alpha: bool) -> ImageTexture:
	var prepared := prepare(image, needs_alpha)
	return ImageTexture.create_from_image(prepared) if prepared != null else null
