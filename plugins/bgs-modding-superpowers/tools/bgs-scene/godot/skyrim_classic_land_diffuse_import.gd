extends RefCounted
## Opt-in CPU import of one qualified Classic or NG land/slot-0 pair. No file I/O or GPU upload.
const Land = preload("res://skyrim_terrain_import.gd")
const Admission = preload("res://scene_json_admission.gd")
const GAME := "skyrim-se-classic"
const GAME_NG := "skyrim-ng"
const HEADER := 128
const SIDE := 256
const MIP_COUNT := 8
const NG_SMALL_SIDE := 4
const NG_SMALL_MIP_COUNT := 2
const MAX_DDS_BYTES := 1024 * 1024
const MAX_LAND_PACKET_BYTES := 2 * 1024 * 1024

static func _reject(code: String, field: String) -> Dictionary:
	return {"ok":false,"mesh":null,"image":null,"binding":null,"error":{"code":code,"field":field}}

static func _sha(bytes: PackedByteArray) -> String:
	var h := HashingContext.new()
	if h.start(HashingContext.HASH_SHA256)!=OK or h.update(bytes)!=OK: return ""
	return h.finish().hex_encode()

static func _decode_mip(bytes: PackedByteArray, selected_mip: int, allow_ng_small: bool) -> Dictionary:
	if bytes.size()<HEADER or bytes.slice(0,4)!="DDS ".to_ascii_buffer() or bytes.decode_u32(4)!=124 or bytes.decode_u32(76)!=32:
		return _reject("dds_header","dds.header")
	var flags := bytes.decode_u32(80)
	var red := bytes.decode_u32(92)
	var blue := bytes.decode_u32(100)
	var alpha := bytes.decode_u32(104)
	var opaque_bgrx := flags==0x40 and red==0xff0000 and blue==0xff and alpha==0
	var small_rgba := allow_ng_small and flags==0x41 and red==0xff and blue==0xff0000 and alpha==0xff000000
	if bytes.decode_u32(84)!=0 or bytes.decode_u32(88)!=32 or bytes.decode_u32(96)!=0xff00 or not (opaque_bgrx or small_rgba):
		return _reject("dds_format","dds.pixel_format")
	var side := NG_SMALL_SIDE if small_rgba else SIDE
	var mip_count := NG_SMALL_MIP_COUNT if small_rgba else MIP_COUNT
	if bytes.decode_u32(8)!=0x2100f or bytes.decode_u32(12)!=side or bytes.decode_u32(16)!=side or bytes.decode_u32(20)!=side*4 or bytes.decode_u32(24)!=1 or bytes.decode_u32(28)!=mip_count or bytes.decode_u32(108)!=0x401008:
		return _reject("dds_layout","dds.layout")
	for at in range(112,128,4):
		if bytes.decode_u32(at)!=0: return _reject("dds_layout","dds.caps")
	var size := HEADER
	var selected_offset := 0
	var selected_side := 0
	for mip in mip_count:
		var width := side >> mip
		if mip==selected_mip:
			selected_offset=size
			selected_side=width
		size += width*width*4
	if bytes.size()!=size: return _reject("dds_extent","dds.mip_chain")
	if selected_mip>=mip_count: return _reject("mip_selection","selected_mip")
	# Create one RGBA8 level without a generic DDS loader or generated mips.
	# The small NG format is already stored R/G/B/A, including source alpha.
	var rgba := PackedByteArray()
	if small_rgba:
		rgba=bytes.slice(selected_offset,selected_offset+selected_side*selected_side*4)
	else:
		rgba.resize(selected_side*selected_side*4)
		for i in range(0,rgba.size(),4):
			rgba[i]=bytes[selected_offset+i+2]
			rgba[i+1]=bytes[selected_offset+i+1]
			rgba[i+2]=bytes[selected_offset+i]
			rgba[i+3]=255
	var img := Image.create_from_data(selected_side,selected_side,false,Image.FORMAT_RGBA8,rgba)
	if img==null or img.is_empty() or img.get_data().size()!=rgba.size(): return _reject("dds_decode","dds.selected_mip")
	return {"ok":true,"image":img,"offset":selected_offset,"side":selected_side,"bytes":rgba.size(),
		"format":"A8B8G8R8" if small_rgba else "X8R8G8B8","mip_count":mip_count,"alpha":"source" if small_rgba else "opaque"}

## `pins` comes from a trusted caller's frozen source selection; this API does
## not reopen the BTR nor resolve a DDS key via host file I/O.
static func import_diffuse(land_bytes: PackedByteArray, dds_bytes: PackedByteArray, pins: Dictionary, offset: Vector3, center: Vector3, scale: float, selected_mip: Variant = 0) -> Dictionary:
	return _import_for_game(land_bytes,dds_bytes,pins,offset,center,scale,selected_mip,GAME)

## NG validates authored slot metadata but consumes only the supplied slot-0 DDS.
static func import_ng_diffuse(land_bytes: PackedByteArray, dds_bytes: PackedByteArray, pins: Dictionary, offset: Vector3, center: Vector3, scale: float, selected_mip: Variant = 0) -> Dictionary:
	return _import_for_game(land_bytes,dds_bytes,pins,offset,center,scale,selected_mip,GAME_NG)

static func _import_for_game(land_bytes: PackedByteArray, dds_bytes: PackedByteArray, pins: Dictionary, offset: Vector3, center: Vector3, scale: float, selected_mip: Variant, expected_game: String) -> Dictionary:
	if pins.get("game")!=expected_game: return _reject("unsupported_game","pins.game")
	if not selected_mip is int or selected_mip<0 or selected_mip>=MIP_COUNT: return _reject("mip_selection","selected_mip")
	if dds_bytes.size()>MAX_DDS_BYTES: return _reject("dds_budget","dds.bytes")
	var checked := Admission.new().admit(land_bytes,MAX_LAND_PACKET_BYTES)
	if not checked.ok: return _reject(checked.error.code,checked.error.path)
	var e: Variant = checked.value
	if not e is Dictionary or not e.get("ok") is bool or not e.ok or e.get("command")!="inspect-land" or not e.has("error") or e.error!=null or not e.get("data") is Dictionary:
		return _reject("producer_envelope","envelope")
	var d: Dictionary = e.data
	if d.get("schema")!=Land.SCHEMA or d.get("game")!=expected_game or d.get("provider_scope")!="frozen-root": return _reject("producer_identity","data")
	var s: Variant = d.get("source")
	if not Land._source(s) or s.logical_path!=pins.get("btr_key") or s.sha256!=pins.get("btr_sha256"):
		return _reject("source_identity","data.source")
	if not Land._textures(d): return _reject("texture_binding","data.texture_slots")
	var key: Variant = pins.get("dds_key")
	var uv_off: Variant = d.get("shader_uv_offset")
	var uv_scale: Variant = d.get("shader_uv_scale")
	if not Land._logical_key(key,"textures/terrain/",".dds") or d.texture_keys[0]!=key or d.texture_slots[0].replace("\\","/").to_lower().trim_prefix("data/")!=key or not Land._float_tuple(uv_off,2) or not Land._float_tuple(uv_scale,2) or uv_off[0]!=0.0 or uv_off[1]!=0.0 or uv_scale[0]!=1.0 or uv_scale[1]!=1.0:
		return _reject("texture_binding","data.texture_slots[0]/shader_uv")
	var digest := _sha(dds_bytes)
	if digest.is_empty() or digest!=pins.get("dds_sha256"): return _reject("dds_identity","pins.dds_sha256")
	var tex := _decode_mip(dds_bytes,selected_mip,expected_game==GAME_NG)
	if not tex.ok: return tex
	var land := Land.import_land(land_bytes,expected_game,offset,center,scale)
	if not land.ok: return _reject(land.error.code,land.error.field)
	return {"ok":true,"mesh":land.mesh,"image":tex.image,"source":land.source,"error":null,
		"binding":{"slot":0,"dds_key":key,"dds_sha256":digest,"dds_bytes":dds_bytes.size(),"source_format":tex.format,"source_mip_count":tex.mip_count,"selected_mip":selected_mip,
			"selected_mip_offset":tex.offset,"selected_mip_bytes":tex.bytes,"selected_mip_width":tex.side,"selected_mip_height":tex.side,
			"alpha":tex.alpha,"source_srgb_declared":false,"preview_color_space":"interpret_as_srgb","v_zero":"first_stored_row","filter":"nearest","address":"clamp_to_edge","gpu_uploaded":false}}
