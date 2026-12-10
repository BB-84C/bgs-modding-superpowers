extends SceneTree
const IMPORTER = "res://skyrim_classic_land_diffuse_import.gd"
const CENTER := Vector3(-255552,-32768,14900)
const SCALE := 1.0 / 1024.0

func sha(bytes:PackedByteArray)->String:
	var h := HashingContext.new()
	h.start(HashingContext.HASH_SHA256)
	h.update(bytes)
	return h.finish().hex_encode()

func need(value:bool, label:String)->bool:
	if not value:
		printerr("CLASSIC_MIP_FAILED ",label)
		quit(1)
	return value

func _initialize()->void:
	call_deferred("_run")

func _run()->void:
	var argv := OS.get_cmdline_user_args()
	if not need(argv.size()==5 and DisplayServer.get_name()=="headless" and RenderingServer.get_rendering_device()==null,"actual device-free manifest run"):return
	var Importer:Script=load(IMPORTER)
	var e:Dictionary=JSON.parse_string(FileAccess.get_file_as_string(argv[4]))
	var land:Array[PackedByteArray]=[]
	var dds:Array[PackedByteArray]=[]
	var baselines:Array[Dictionary]=[]
	var offsets:Array[Vector3]=[]
	for i in 2:
		var s:Dictionary=e.cases[i]
		land.append(FileAccess.get_file_as_bytes(argv[2*i]));dds.append(FileAccess.get_file_as_bytes(argv[2*i+1]))
		offsets.append(Vector3(s.offset[0],s.offset[1],s.offset[2]))
		if not need(sha(land[i])==s.packet_sha and sha(dds[i])==s.pins.dds_sha256,"exact real fixture bytes"):return
		var original:Dictionary=Importer.import_diffuse(land[i],dds[i],s.pins,offsets[i],CENTER,SCALE)
		if not need(original.ok and original.binding.selected_mip==0 and sha(original.image.get_data())==s.mips[0].rgba_sha,"unchanged legacy six-argument import"):return
		baselines.append(original)
	# Check the explicit method's runtime signature so the old module fails
	# deterministically after real legacy import instead of aborting at parse time.
	var accepts_choice:=false
	for m in Importer.get_script_method_list():
		if m.name=="import_diffuse": accepts_choice=m.args.size()==7
	if not need(accepts_choice,"explicit source mip selector absent; legacy mip0 accepted for both real inputs"):return
	var observed:Array=[]
	for i in 2:
		var s:Dictionary=e.cases[i]
		var rows:Array=[];var offset:=offsets[i];var base:Dictionary=baselines[i]
		for level in 8:
			var r:Dictionary=Importer.call("import_diffuse",land[i],dds[i],s.pins,offset,CENTER,SCALE,level)
			if not need(r.ok and r.mesh is ArrayMesh and r.image is Image,"select real source level "+str(level)+" "+str(r.get("error"))):return
			var image:Image=r.image;var binding:Dictionary=r.binding;var want:Dictionary=s.mips[level]
			var arr:Array=r.mesh.surface_get_arrays(0)
			var hs:Array=[sha(arr[Mesh.ARRAY_VERTEX].to_byte_array()),sha(arr[Mesh.ARRAY_TEX_UV].to_byte_array()),sha(arr[Mesh.ARRAY_INDEX].to_byte_array())]
			if not need(r.source==base.source and r.source.logical_path==s.pins.btr_key and r.source.sha256==s.pins.btr_sha256 and binding.slot==0 and binding.dds_key==base.binding.dds_key and binding.dds_sha256==base.binding.dds_sha256 and binding.source_mip_count==8 and not binding.gpu_uploaded and hs==s.mesh_shas and arr[Mesh.ARRAY_VERTEX].size()==int(s.counts[0]) and arr[Mesh.ARRAY_INDEX].size()==3*int(s.counts[1]) and r.mesh.get_surface_count()==1 and r.mesh.surface_get_material(0)==null,"same original XYZ/UV/indices and source binding at every level"):return
			var hh:=sha(image.get_data())
			if not need(binding.selected_mip==level and int(binding.selected_mip_offset)==int(want.offset) and int(binding.selected_mip_bytes)==int(want.bytes) and int(binding.selected_mip_width)==int(want.width) and int(binding.selected_mip_height)==int(want.height) and image.get_format()==Image.FORMAT_RGBA8 and image.get_width()==int(want.width) and image.get_height()==int(want.height) and not image.has_mipmaps() and hh==want.rgba_sha,"exact stored level metadata and all Image bytes at level "+str(level)):return
			if level==0 and not need(base.binding==binding and base.image.get_data()==image.get_data(),"implicit equals explicit 0"):return
			if level==1 and not need(not s.resample_witness.nearest_sha.has(hh) and hh!=s.resample_witness.box_rounded_sha,"stored level differs from tested adjacent resampling controls"):return
			rows.append({"level":level,"offset":binding.selected_mip_offset,"bytes":binding.selected_mip_bytes,"width":image.get_width(),"height":image.get_height(),"rgba_sha":hh})
		observed.append({"pins":s.pins,"levels":rows,"geometry_sha":s.mesh_shas,"witness_control_sha":s.resample_witness})
	var bads:Dictionary={}
	for x in ["negative","ninth","float","bool","string","null","other_source","truncated_tail_mip0","truncated_tail_mip7","extra_chain_byte"]:
		var ds:=dds[0].duplicate();var s:Dictionary=e.cases[0].pins.duplicate(true);var level:Variant=0;var code:="mip_selection"
		match x:
			"negative":level=-1
			"ninth":level=8
			"float":level=1.5
			"bool":level=true
			"string":level="1"
			"null":level=null
			"other_source":ds=dds[1];level=3;code="dds_identity"
			"truncated_tail_mip0":ds.resize(ds.size()-1);s.dds_sha256=sha(ds);code="dds_extent"
			"truncated_tail_mip7":ds.resize(ds.size()-1);s.dds_sha256=sha(ds);level=7;code="dds_extent"
			"extra_chain_byte":ds.append(0);s.dds_sha256=sha(ds);level=1;code="dds_extent"
		var r:Dictionary=Importer.call("import_diffuse",land[0],ds,s,offsets[0],CENTER,SCALE,level)
		if not need(not r.ok and r.mesh==null and r.image==null and r.binding==null and r.error.code==code,"atomic reject "+x+" "+str(r.get("error"))):return
		bads[x]=code
	print("CLASSIC_MIP_REAL ",JSON.stringify({"pid":OS.get_process_id(),"positives":observed,"negatives":bads,"explicit0_matches_default":true}));quit(0)
