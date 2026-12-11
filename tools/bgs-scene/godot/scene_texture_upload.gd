extends RefCounted
## Godot ImageTexture's compressed DXT1 path may sample it as RGB BC1 (observed
## on D3D12): index 3 of a punch-through block returns opaque black. Preserve the
## authored alpha before upload only when a material actually consumes it.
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
