extends SceneTree
const LAND=preload("res://skyrim_terrain_import.gd")
const MODULE="res://skyrim_classic_land_diffuse_import.gd"
const CENTER:=Vector3(-255552,-32768,14900)
const SCALE:=1.0/1024.0

func sha(b:PackedByteArray)->String:
	var h:=HashingContext.new(); h.start(HashingContext.HASH_SHA256); h.update(b); return h.finish().hex_encode()
func ok(v:bool,label:String)->bool:
	if not v:printerr("CLASSIC_DIFFUSE_FAILED ",label);quit(1)
	return v
func _initialize()->void:
	call_deferred("_run")
func _run()->void:
	var a:=OS.get_cmdline_user_args()
	if not ok(a.size()==5 and DisplayServer.get_name()=="headless" and RenderingServer.get_rendering_device()==null,"real no-device Godot and manifest"):return
	var cases:Array=JSON.parse_string(FileAccess.get_file_as_string(a[4])).cases
	var packets:Array[PackedByteArray]=[];var files:Array[PackedByteArray]=[]
	for i in 2:
		var p:=FileAccess.get_file_as_bytes(a[i*2]);var d:=FileAccess.get_file_as_bytes(a[i*2+1]);packets.append(p);files.append(d)
		if not ok(sha(p)==cases[i].packet_sha and sha(d)==cases[i].pins.dds_sha256,"frozen real input"):return
	if not ok(FileAccess.file_exists(MODULE),"explicit product entry absent"):return
	var imp:Script=load(MODULE);var actual:=[];var imgs:Array[Image]=[]
	for i in 2:
		var z:Dictionary=cases[i];var o:=Vector3(z.offset[0],z.offset[1],0);var r:Dictionary=imp.import_diffuse(packets[i],files[i],z.pins,o,CENTER,SCALE)
		if not ok(r.ok and r.image is Image and r.mesh is ArrayMesh and r.error==null,"actual source import "+str(r.get("error"))):return
		var img:Image=r.image;var mesh:ArrayMesh=r.mesh;var ar:=mesh.surface_get_arrays(0);var vv:PackedVector3Array=ar[Mesh.ARRAY_VERTEX];var uu:PackedVector2Array=ar[Mesh.ARRAY_TEX_UV];var ii:PackedInt32Array=ar[Mesh.ARRAY_INDEX];var hh:=[sha(vv.to_byte_array()),sha(uu.to_byte_array()),sha(ii.to_byte_array())];var prefix:Dictionary=r.binding
		if not ok(img.get_format()==Image.FORMAT_RGBA8 and img.get_width()==256 and img.get_height()==256 and not img.has_mipmaps() and sha(img.get_data())==z.image_sha and mesh.get_surface_count()==1 and mesh.surface_get_material(0)==null and vv.size()==int(z.counts[0]) and ii.size()==3*int(z.counts[1]) and uu.size()==vv.size() and hh==z.mesh_shas,"actual full mip-0 Image and original XYZ/UV/index hashes kept: "+JSON.stringify({"image":sha(img.get_data()),"first":img.get_data().slice(0,16).hex_encode(),"shape":[img.get_width(),img.get_height(),img.get_format(),img.has_mipmaps()],"actual":[hh,vv.size(),ii.size()],"expect":z})):return
		if not ok(r.source.sha256==z.pins.btr_sha256 and r.source.logical_path==z.pins.btr_key and prefix.slot==0 and prefix.dds_key==z.pins.dds_key and prefix.dds_sha256==z.pins.dds_sha256 and prefix.source_format=="X8R8G8B8" and prefix.source_mip_count==8 and prefix.selected_mip==0 and not prefix.gpu_uploaded and prefix.filter=="nearest" and prefix.address=="clamp_to_edge" and prefix.source_srgb_declared==false,"bound caller identity and diagnostic assumptions"):return
		imgs.append(img);actual.append({"pins":z.pins,"image_sha":sha(img.get_data()),"mesh_shas":hh,"counts":[vv.size(),ii.size()/3],"binding":prefix})
	var neq:=0;var pairs:=PackedByteArray()
	for x in 256:
		var b:Color=imgs[0].get_pixel(x,0);var n:Color=imgs[1].get_pixel(x,255)
		if b!=n:neq+=1
		for c in [b,n]:pairs.append_array(PackedByteArray([c.r8,c.g8,c.b8]))
	if not ok(neq==230 and sha(pairs)==JSON.parse_string(FileAccess.get_file_as_string(a[4])).edge_sha,"reproduce all 256 original border texel pairs, 26 equal/230 different"):return
	var seed:Dictionary=cases[0];var refuses:Dictionary={}
	for k in ["wrong_game","wrong_packet_game","wrong_btr_key","wrong_btr_hash","wrong_dds_key","wrong_dds_hash","same_key_neighbor_bytes","swapped_manifest","incorrect_slot_raw","wrong_uv_transform","truncated","wrong_magic","wrong_format","wrong_pitch","wrong_dims","mip_count","mip_tail","budget","bad_indices"]:
		var p:=packets[0];var d:=files[0].duplicate();var spec:Dictionary=seed.pins.duplicate(true);var code:="";var use_hash:=false;var env:Dictionary=JSON.parse_string(p.get_string_from_utf8())
		match k:
			"wrong_game":spec.game="skyrim-ng";code="unsupported_game"
			"wrong_packet_game":env.data.game="skyrim-ng";p=JSON.stringify(env).to_utf8_buffer();code="producer_identity"
			"wrong_btr_key":spec.btr_key="meshes/terrain/../bad.btr";code="source_identity"
			"wrong_btr_hash":spec.btr_sha256="a".repeat(64);code="source_identity"
			"wrong_dds_key":spec.dds_key="textures/terrain/../bad.dds";code="texture_binding"
			"wrong_dds_hash":spec.dds_sha256="b".repeat(64);code="dds_identity"
			"same_key_neighbor_bytes":d=files[1];code="dds_identity"
			"swapped_manifest":spec.dds_key=cases[1].pins.dds_key;spec.dds_sha256=cases[1].pins.dds_sha256;d=files[1];code="texture_binding"
			"incorrect_slot_raw":env.data.texture_slots[0]="Textures\\Terrain\\Tamriel\\foo.dds";p=JSON.stringify(env).to_utf8_buffer();code="texture_binding"
			"wrong_uv_transform":env.data.shader_uv_scale=[2,1];p=JSON.stringify(env).to_utf8_buffer();code="texture_binding"
			"truncated":d=d.slice(0,127);use_hash=true;code="dds_header"
			"wrong_magic":d[0]=0;use_hash=true;code="dds_header"
			"wrong_format":d.encode_u32(104,0xff000000);use_hash=true;code="dds_format"
			"wrong_pitch":d.encode_u32(20,2048);use_hash=true;code="dds_layout"
			"wrong_dims":d.encode_u32(16,128);use_hash=true;code="dds_layout"
			"mip_count":d.encode_u32(28,7);use_hash=true;code="dds_layout"
			"mip_tail":d.resize(d.size()-1);use_hash=true;code="dds_extent"
			"budget":d.resize(1024*1024+1);code="dds_budget"
			"bad_indices":env.data.indices[0]=65535;p=JSON.stringify(env).to_utf8_buffer();code="triangle_index"
		if use_hash:spec.dds_sha256=sha(d)
		var rr:Dictionary=imp.import_diffuse(p,d,spec,Vector3(seed.offset[0],seed.offset[1],0),CENTER,SCALE)
		if not ok(not rr.ok and rr.mesh==null and rr.image==null and rr.binding==null and rr.error.code==code,"atomic refusal "+k+" "+str(rr.get("error"))):return
		refuses[k]=code
	print("CLASSIC_DIFFUSE_REAL ",JSON.stringify({"pid":OS.get_process_id(),"positives":actual,"refusals":refuses,"border_pairs":256,"border_equal":26,"border_different":neq,"edge_sha":sha(pairs)}));quit(0)
