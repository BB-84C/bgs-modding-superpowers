extends SceneTree
# Binary stdin: u32 manifest bytes, UTF-8 JSON, then each original land packet and DDS in manifest order.
const Module = preload("res://skyrim_classic_land_diffuse_import.gd")
var imp: Script = Module
func _initialize() -> void:
	call_deferred("_run")
func good(v: bool, what: String) -> bool:
	if not v:
		printerr("NG_DIFFUSE_FAIL ",what)
		quit(1)
	return v
func sha(a: PackedByteArray) -> String:
	var h:=HashingContext.new()
	h.start(HashingContext.HASH_SHA256); h.update(a)
	return h.finish().hex_encode()
func check_image(q: Dictionary, w: int, hash_expected: String) -> bool:
	return q.ok and q.mesh is ArrayMesh and q.image is Image and q.error==null and q.image.get_width()==w and q.image.get_height()==w and q.image.get_format()==Image.FORMAT_RGBA8 and not q.image.has_mipmaps() and sha(q.image.get_data())==hash_expected
func refused(q: Dictionary, reason: String) -> bool:
	return not q.ok and q.mesh==null and q.image==null and q.binding==null and q.error.code==reason
func _run() -> void:
	if not good(DisplayServer.get_name()=="headless" and RenderingServer.get_rendering_device()==null,"real no-device renderer"):return
	var head:=OS.read_buffer_from_stdin(4);var sz:=head.decode_u32(0)
	if not good(sz>0 and sz<262144,"bounded exact manifest"):return
	var manifest:Dictionary=JSON.parse_string(OS.read_buffer_from_stdin(sz).get_string_from_utf8());var out:Array=[];var saved:={};var native_large:={};var images:={};var keys:={};var widths:={}
	for a in manifest.cases:
		var p:=OS.read_buffer_from_stdin(int(a.packet_size));var b:=OS.read_buffer_from_stdin(int(a.dds_size))
		if not good(sha(p)==a.packet_sha and sha(b)==a.pins.dds_sha256,"each actual source stdin and exact key"):return
		if not good(imp.get_script_method_list().any(func(m):return m.name=="import_ng_diffuse"),"explicit NG slot0 entry missing"):return
		var o:=Vector3(a.offset[0],a.offset[1],0);var results:Array=[]
		for k in 2:
			var expected:Dictionary=a.mips[k];var q:Dictionary=imp.call("import_ng_diffuse",p,b,a.pins,o,Vector3.ZERO,1.0,k)
			if not good(check_image(q,int(expected.width),expected.rgba_sha),"actual input+mip and RGBA "+str([a.pins.dds_key,k,q.get("error")])):return
			var mm: ArrayMesh=q.mesh;var ar:Array=mm.surface_get_arrays(0);var v:PackedVector3Array=ar[Mesh.ARRAY_VERTEX];var uv:PackedVector2Array=ar[Mesh.ARRAY_TEX_UV];var ix:PackedInt32Array=ar[Mesh.ARRAY_INDEX];var hashes=[sha(v.to_byte_array()),sha(uv.to_byte_array()),sha(ix.to_byte_array())];var c:Dictionary=q.binding
			if not good(hashes==a.mesh_sha and mm.get_surface_count()==1 and mm.surface_get_material(0)==null and q.source.logical_path==a.pins.btr_key and q.source.sha256==a.pins.btr_sha256,"actual original coordinates/UV/triangle lanes, no material or altered source"):return
			if not good(c.dds_key==a.pins.dds_key and c.dds_sha256==a.pins.dds_sha256 and c.source_format==a.format and c.source_mip_count==int(a.mip_count) and c.selected_mip==k and c.selected_mip_offset==int(expected.offset) and c.selected_mip_bytes==int(expected.stored_bytes) and c.alpha==("opaque" if a.format=="X8R8G8B8" else "source") and c.slot==0 and not c.gpu_uploaded,"strict native source and selected mip metadata"):return
			var h:String=expected.rgba_sha;var cache_id:String=sha(b)+":"+str(k)
			if not images.has(cache_id):images[cache_id]=q.image
			if not good(sha(images[cache_id].get_data())==h,"consumer may share after every key is checked"):return
			results.append({"mip":k,"rgba":h,"mesh":hashes,"source_format":c.source_format,"bytes":c.selected_mip_bytes,"offset":c.selected_mip_offset})
		keys[a.pins.dds_key]=true;widths[a.format]=widths.get(a.format,0)+1
		out.append({"pins":a.pins,"mips":results})
		if a.format=="A8B8G8R8" and saved.is_empty():saved={"packet":p,"dds":b,"pins":a.pins,"offset":o}
		if a.format=="X8R8G8B8" and native_large.is_empty():native_large={"packet":p,"dds":b,"pins":a.pins,"offset":o,"rgba":a.mips[0].rgba_sha}
	if not good(out.size()==36 and keys.size()==36 and images.size()==34 and widths=={"X8R8G8B8":16,"A8B8G8R8":20},"36 bindings and 17 unique assets x 2 mips"):return
	var synth:PackedByteArray=saved.dds.duplicate();var p0:=PackedByteArray();var p1:=PackedByteArray()
	for i in 20:
		var rgba:=PackedByteArray([17+i,75-i,170+i*2,7+i*9]);synth[128+4*i]=rgba[0];synth[129+4*i]=rgba[1];synth[130+4*i]=rgba[2];synth[131+4*i]=rgba[3]
		if i<16:p0.append_array(rgba)
		else:p1.append_array(rgba)
	var sp:Dictionary=saved.pins.duplicate(true);sp.dds_sha256=sha(synth)
	for j in 2:
		var q:Dictionary=imp.call("import_ng_diffuse",saved.packet,synth,sp,saved.offset,Vector3.ZERO,1.0,j)
		if not good(check_image(q,4>>j,sha(p0 if j==0 else p1)),"synthetic non-constant RGB and varying alpha on each real native mip"):return
	var neg:={}
	for k in ["rgb_mask","alpha_mask","pixel_flags","pitch","dims","mips","trailing","truncated","extra_caps","fourcc","missing_mip","float_mip","wrong_sha","wrong_pin_key","wrong_raw_slot","wrong_uv","wrong_game_ng","classic_rejects_small"]:
		var b:=synth.duplicate();var sp0:Dictionary=sp.duplicate(true);var reason:="dds_format";var mip:Variant=0;var packet:PackedByteArray=saved.packet;var call_method:="import_ng_diffuse"
		match k:
			"rgb_mask":b.encode_u32(92,0xff0000)
			"alpha_mask":b.encode_u32(104,0)
			"pixel_flags":b.encode_u32(80,0x40)
			"pitch":b.encode_u32(20,32);reason="dds_layout"
			"dims":b.encode_u32(12,8);reason="dds_layout"
			"mips":b.encode_u32(28,3);reason="dds_layout"
			"trailing":b.append(9);reason="dds_extent"
			"truncated":b.resize(b.size()-1);reason="dds_extent"
			"extra_caps":b.encode_u32(112,512);reason="dds_layout"
			"fourcc":b.encode_u32(84,0x30315844)
			"missing_mip":mip=2;reason="mip_selection"
			"float_mip":mip=1.0;reason="mip_selection"
			"wrong_sha":reason="dds_identity"
			"wrong_pin_key":sp0.dds_key=native_large.pins.dds_key;reason="texture_binding"
			"wrong_raw_slot":
				var x:Dictionary=JSON.parse_string(packet.get_string_from_utf8());x.data.texture_slots[0]=x.data.texture_slots[1];packet=JSON.stringify(x).to_utf8_buffer();reason="texture_binding"
			"wrong_uv":
				var x:Dictionary=JSON.parse_string(packet.get_string_from_utf8());x.data.shader_uv_offset=[0,1];packet=JSON.stringify(x).to_utf8_buffer();reason="texture_binding"
			"wrong_game_ng":sp0.game="skyrim-se-classic";reason="unsupported_game"
			"classic_rejects_small":
				var x:Dictionary=JSON.parse_string(packet.get_string_from_utf8());x.data.game="skyrim-se-classic";packet=JSON.stringify(x).to_utf8_buffer();sp0.game="skyrim-se-classic";call_method="import_diffuse"
		sp0.dds_sha256="f".repeat(64) if k=="wrong_sha" else sha(b)
		var rr:Dictionary=imp.call(call_method,packet,b,sp0,saved.offset,Vector3.ZERO,1.0,mip)
		if not good(refused(rr,reason),"atomic refusal "+k+" expected "+reason+": "+str(rr.get("error"))):return
		neg[k]=reason
	var large:Dictionary=JSON.parse_string(native_large.packet.get_string_from_utf8());large.data.game="skyrim-se-classic";var cp:Dictionary=native_large.pins.duplicate(true);cp.game="skyrim-se-classic"
	var baseline:=Module.import_diffuse(JSON.stringify(large).to_utf8_buffer(),native_large.dds,cp,native_large.offset,Vector3.ZERO,1.0)
	if not good(check_image(baseline,256,native_large.rgba) and baseline.binding.source_mip_count==8 and baseline.binding.alpha=="opaque","Classic gate and 256 lane unchanged (contract fixture, not new Classic asset evidence)"):return
	print("NG_DIFFUSE_OK ",JSON.stringify({"actual":out,"refused":neg,"bindings":keys.size(),"unique_content_mip_images":images.size(),"real_no_device":true,"synthetic_variable_alpha":[sha(p0),sha(p1)],"classic_contract_fixture_preserved":true}))
	quit(0)
