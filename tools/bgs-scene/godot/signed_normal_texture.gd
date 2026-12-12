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

static func wrap(rid: RID) -> Texture2DRD:
	var texture := Texture2DRD.new()
	texture.texture_rd_rid = rid
	return texture
