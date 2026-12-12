extends RefCounted
## A signed BC5 page cannot be uploaded through Image.FORMAT_RGTC_RG
## (which exposes a UNORM sampler). Share the native signed texture view.

static func create(rd: RenderingDevice, width: int, height: int, levels: int, bytes: PackedByteArray) -> RID:
	if rd == null or not ClassDB.class_has_integer_constant("RenderingDevice", "DATA_FORMAT_BC5_SNORM_BLOCK"):
		return RID()
	var format: int = ClassDB.class_get_integer_constant("RenderingDevice", "DATA_FORMAT_BC5_SNORM_BLOCK")
	if not rd.texture_is_format_supported_for_usage(format, RenderingDevice.TEXTURE_USAGE_SAMPLING_BIT):
		return RID()
	var spec := RDTextureFormat.new()
	spec.format = format
	spec.width = width
	spec.height = height
	spec.mipmaps = levels
	spec.usage_bits = RenderingDevice.TEXTURE_USAGE_SAMPLING_BIT | RenderingDevice.TEXTURE_USAGE_CAN_COPY_FROM_BIT
	return rd.texture_create(spec, RDTextureView.new(), [bytes])

## Portable preview view. Rebase signed BC4 endpoints monotonically into UNORM,
## then use Godot's BC5 decoder. Indices and the 6/8-entry palette mode are
## preserved, including the clamped -128/-127 tie in eight-entry blocks.
## RGB sampling is linear; the shader reverses the XY bias and rebuilds Z.
static func preview_image(width: int, height: int, bytes: PackedByteArray, levels: int = 1) -> Image:
	var expected := 0
	for level in levels:
		expected += ceili(maxi(1,width >> level) / 4.0) * ceili(maxi(1,height >> level) / 4.0) * 16
	if width < 1 or height < 1 or bytes.size() != expected:
		return null
	var biased := bytes.duplicate()
	for offset in range(0, biased.size(), 8):
		var a: int = bytes[offset]
		var b: int = bytes[offset+1]
		biased[offset] = maxi(0,a-129) if a >= 128 else a+128
		biased[offset+1] = maxi(0,b-129) if b >= 128 else b+128
		if a == 129 and b == 128:
			biased[offset] = 1
	var image := Image.create_from_data(width,height,levels>1,Image.FORMAT_RGTC_RG,biased)
	if image == null or image.is_empty() or image.decompress() != OK:
		return null
	image.convert(Image.FORMAT_RGBA8)
	return image

static func wrap(rid: RID) -> Texture2DRD:
	var texture := Texture2DRD.new()
	texture.texture_rd_rid = rid
	return texture
