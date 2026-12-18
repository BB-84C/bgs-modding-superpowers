extends RefCounted
## SYNTHETIC MEMORY fixture only. Not an exporter and never writes a package/run.
const V = preload("res://scene_package_validation.gd")
var v = V.new()
var payloads: Dictionary = {}

func identity(tx: float = 0.0) -> Array:
	return [1,0,0,tx,0,1,0,0,0,0,1,0,0,0,0,1]

func floats(values: Array) -> PackedByteArray:
	var bytes = PackedByteArray(); bytes.resize(values.size()*4)
	for i in range(values.size()): bytes.encode_float(i*4,values[i])
	return bytes

func source(id: String, logical: String, size: int, cdb: bool = false) -> Dictionary:
	return {"source_id":id,"origin":"explicit-cdb" if cdb else "frozen-root","logical_path":logical,
		"physical_path":"C:/bgs-scene-synthetic/materials.cdb" if cdb else "C:/bgs-scene-synthetic/frozen/"+logical,
		"bytes":size,"sha256":v.sha(("SYNTHETIC SOURCE RECEIPT ONLY "+id).to_utf8_buffer())}

func file(scene: Dictionary, id: String, path: String, bytes: PackedByteArray) -> void:
	payloads[path]=bytes
	scene.files.append({"file_id":id,"path":path,"bytes":bytes.size(),"sha256":v.sha(bytes)})

func binding(role: String, texture: Variant = null) -> Dictionary:
	var constant = [0,0,0,1]
	if role=="color": constant=[0.2,0.3,0.4,1]
	elif role=="normal": constant=[0,0,1,1]
	elif role=="roughness": constant=[0.5,0,0,1]
	elif role=="occlusion": constant=[1,0,0,1]
	return {"role":role,"kind":"texture" if texture!=null else "authored_constant", "logical_path":"textures/"+texture+".dds" if texture!=null else "", "constant":constant,"texture_id":texture}

func uv(second: bool = false) -> Dictionary:
	return {"source_channel":2 if second else 1,"coordinates":1 if second else 0,"scale":[1,2],"offset":[0,0],"address":0}

func layer(second: bool) -> Dictionary:
	var bindings: Array = []
	for role in V.ROLES: bindings.append(binding(role))
	return {"bindings":bindings,"uv":uv(second),"normal_strength":0.75,"color_transform":{"operation":1,"linear_tint":[0.5,0.6,0.7,0]}}

func add_texture(scene: Dictionary, id: String, src_id: String, kind: String, value: String, format: String, width: int, height: int, channels: int, levels: int, texel: Array) -> void:
	var mips: Array = []; var all = PackedByteArray(); var offset=128
	var w=width; var h=height
	for level_index in range(levels):
		# The native v1 package retains DDS slices, not decoded float texels.
		var block=8 if format in ["BC1","BC4_UNORM"] else 16
		var row=w*4 if format=="RGBA8" else maxi(1,(w+3)/4)*block
		var size=row*h if format=="RGBA8" else row*maxi(1,(h+3)/4)
		var data := PackedByteArray(); data.resize(size); data.fill(int(texel[0]*255))
		mips.append({"level":level_index,"width":w,"height":h,"source_offset_bytes":offset,"source_row_pitch_bytes":row,"source_bytes":size,
			"offset_bytes":all.size(),"texel_count":w*h,"bytes":data.size(),"sha256":v.sha(data)})
		all.append_array(data); offset+=size; w=maxi(1,w >> 1); h=maxi(1,h >> 1)
	var src = source(src_id,"textures/"+id+".dds",offset)
	scene.sources.append(src)
	file(scene,"f-"+id,"textures/"+id+".bc",all)
	scene.textures.append({"texture_id":id,"source_id":src_id,"qualifier":{"kind":kind,"value":value},"source_format":format,
		"srgb_tagged":false,"header_bytes":128,"dxgi_format":0,"width":width,"height":height,"mip_count":levels,
		"domain":"linear-rgba" if channels==4 else ("signed-tangent-xy" if channels==2 else "linear-r"),
		"image_format":{"BC1":"DXT1","BC3":"DXT5","RGBA8":"RGBA8","BC4_UNORM":"RGTC_R"}[format],"channels":channels,"file_id":"f-"+id,"mips":mips})

func add_surface(scene: Dictionary, index: int, two: bool) -> void:
	var sid="s%d"%index; var aid="a%d"%index
	scene.sources.append(source("nif%d"%index,"meshes/unit%d.nif"%index,100))
	scene.sources.append(source("mesh%d"%index,"geometries/unit%d.mesh"%index,100))
	scene.assets.append({"asset_id":aid,"nif_source_id":"nif%d"%index,"cdb_source_id":"cdb","root_block":0,"surface_ids":[sid]})
	var geometry: Dictionary = {}
	var vertices=floats([0,0,0,0,0, 1,0,0,1,0, 0,1,0,0,1])
	var frames=floats([0,0,1,1,0,0,1, 0,0,1,1,0,0,1, 0,0,1,1,0,0,1])
	var indices=PackedByteArray(); indices.resize(12)
	for i in range(3): indices.encode_u32(i*4,i)
	var rgba=PackedByteArray([0,0,0,255,0,0,0,255,0,0,0,255])
	var uv2=floats([0.25,0.5,0.75,0.5,0.25,0.9])
	for row in [["vertices",20,vertices],["frames",28,frames],["indices",4,indices],["rgba8",4,rgba],["uv2",8,uv2]]:
		var present=row[0]!="uv2" or two
		var fid=sid+"-"+row[0]
		if present: file(scene,fid,"geometry/"+fid+".bin",row[2])
		geometry[row[0]]={"file_id":fid if present else null,"count":3 if present else 0,"stride_bytes":row[1]}
	var raster={"alpha":1,"alpha_blend":false,"alpha_test":false,"two_sided":false,"z_test":true,"z_write":true}
	var material: Dictionary
	if two:
		material={"kind":"fixed-opaque-two-layer-v1","raster":raster,"layers":[layer(false),layer(true)],
			"blender":{"position":0.5,"effective_contrast_uniform":1,"mask_intensity":1,"vertex_channel":0,"use_vertex_mask":true,"use_detail_mask":true,
				"channels":{"color":true,"normal":true,"roughness":false,"metalness":true,"occlusion":true},"normal_mode":1},
			"blender_mask":{"purpose":"blender","kind":"texture","logical_path":"textures/t2.dds","linear_r":1,"texture_id":"t2","uv":uv(false)},
			"detail_mask":{"purpose":"global_detail","kind":"texture","logical_path":"textures/t2.dds","linear_r":1,"texture_id":"t3","uv":uv(true)},"detail_enabled":true}
	else:
		var bindings: Array = []
		for role in V.ROLES: bindings.append(binding(role,"t0" if role=="color" else null))
		material={"kind":"single-layer-v1","raster":raster,"bindings":bindings,"uv":{"coordinates":0,"scale":[1,1],"offset":[0,0],"wrap_u":true,"wrap_v":false},
			"normal_strength":1,"color_transform":{"operation":0,"linear_tint":[1,1,1,0]},"vertex_color_affects_material":false}
	scene.surfaces.append({"surface_id":sid,"asset_id":aid,"source_surface_index":0,"geometry_block":4,"mesh_slot":0,"name":"Synthetic triangle",
		"mesh_source_id":"mesh%d"%index,"logical_material":"materials/unit%d.mat"%index,"material_source_id":"cdb","source_world":identity(2),"vertex_count":3,"index_count":3,"geometry":geometry,"material":material})

func make(two: bool = false, color_format: String = "BC3", color_width: int = 4, color_height: int = 2, color_levels: int = 3) -> Dictionary:
	payloads={}
	var hash=v.sha("SYNTHETIC UNIT IDENTITY, NOT A NATIVE EXPORT".to_utf8_buffer())
	var scene={"schema":"bgs-scene-cpu-package/v1","artifact_kind":"native_export","dataset_id":"synthetic-memory-unit-only","revision":1,"game":"starfield",
		"coordinate_contract":"row-major-column-vector-root-once-source-v1","producer":{"executable_sha256":hash,"source_manifest_sha256":hash},
		"provider":{"scope":"frozen-root","root":"C:/bgs-scene-synthetic/frozen"},"sources":[source("cdb","materials.cdb",2048,true)],
		"assets":[],"models":[],"surfaces":[],"instances":[],"draws":[],"textures":[],"files":[],"counts":{},"budgets":[]}
	add_texture(scene,"t0","src-color","lit-role","color",color_format,color_width,color_height,4,color_levels,[0.2,0.3,0.4,1])
	add_surface(scene,0,false)
	if two:
		add_surface(scene,1,true)
		add_texture(scene,"t2","src-mask","scalar-mask","blender","BC4_UNORM",2,2,1,2,[0.5])
		add_texture(scene,"t3","src-mask-alias","scalar-mask","global_detail","BC4_UNORM",2,2,1,2,[0.5])
		# Same encoded DDS identity/pixels, distinct purpose rows and payloads.
		scene.sources[-1]=scene.sources[-2].duplicate(true)
		scene.sources[-1].source_id="src-mask-alias"
	for i in range(2 if two else 1):
		scene.models.append({"model_id":"model%d"%i,"asset_id":"a%d"%i})
		scene.instances.append({"instance_id":"instance%d"%i,"model_id":"model%d"%i,"placement_source":identity(float(i)*3)})
		scene.draws.append({"draw_id":"draw%d"%i,"model_id":"model%d"%i,"instance_id":"instance%d"%i,"surface_id":"s%d"%i,"effective_world_source":identity(float(i)*3+2)})
	scene.models.append({"model_id":"alias","asset_id":"a0"})
	scene.instances.append({"instance_id":"alias-instance","model_id":"alias","placement_source":identity(7)})
	scene.draws.append({"draw_id":"alias-draw","model_id":"alias","instance_id":"alias-instance","surface_id":"s0","effective_world_source":identity(9)})
	return {"scene":scene,"payloads":payloads}

func encode(bundle: Dictionary, rehash: bool = true) -> PackedByteArray:
	var scene=bundle.scene; var data=bundle.payloads
	if rehash:
		for file in scene.files:
			file.bytes=data[file.path].size(); file.sha256=v.sha(data[file.path])
		for t in scene.textures:
			var desc: Dictionary
			for file in scene.files:
				if file.file_id==t.file_id: desc=file
			for m in t.mips: m.sha256=v.sha(data[desc.path].slice(int(m.offset_bytes),int(m.offset_bytes)+int(m.bytes)))
	var count={"assets":scene.assets.size(),"models":scene.models.size(),"surfaces":scene.surfaces.size(),"instances":scene.instances.size(),"draws":scene.draws.size(),"textures":scene.textures.size(),"sources":scene.sources.size(),"files":scene.files.size(),"vertices":0,"indices":0,"geometry_bytes":0,"texture_bytes":0,"payload_bytes":0}
	var max_geometry=0; var max_surfaces=0
	for a in scene.assets:
		var size=0; max_surfaces=maxi(max_surfaces,a.surface_ids.size())
		for s in scene.surfaces:
			if s.asset_id!=a.asset_id: continue
			count.vertices+=int(s.vertex_count); count.indices+=int(s.index_count)
			for stream in s.geometry.values(): size+=int(stream.count)*int(stream.stride_bytes)
		count.geometry_bytes+=size; max_geometry=maxi(max_geometry,size)
	for t in scene.textures:
		for file in scene.files:
			if file.file_id==t.file_id: count.texture_bytes+=int(file.bytes)
	for file in scene.files: count.payload_bytes+=int(file.bytes)
	scene.counts=count
	var unique=0; var maximum=0; var seen: Dictionary = {}; var scratch=0
	for src in scene.sources:
		maximum=maxi(maximum,int(src.bytes)); var key=JSON.stringify([src.physical_path.to_lower(),int(src.bytes),src.sha256])
		if not seen.has(key): unique+=int(src.bytes); seen[key]=true
	for t in scene.textures: scratch=maxi(scratch,int(t.width)*int(t.channels)*4)
	var measured={"models":count.models,"instances":count.instances,"draws":count.draws,"object_surfaces":max_surfaces,"source_file_bytes":maximum,"unique_input_bytes":unique,"object_input_bytes":unique,"geometry_bytes":count.geometry_bytes,"object_geometry_bytes":max_geometry,"textures":count.textures,"decoded_texture_bytes":count.texture_bytes,"decode_scratch_bytes":scratch,"manifest_bytes":0,"output_bytes":0,"working_set_estimate_bytes":0,"working_set_headroom_bytes":V.DEFAULTS.working_set_headroom_bytes}
	scene.budgets=[]
	for name in V.DEFAULTS: scene.budgets.append({"name":name,"limit":V.DEFAULTS[name],"origin":"default","observed":measured[name]})
	var previous=-1
	for unused in range(8):
		var bytes=JSON.stringify(scene,"",true,true).to_utf8_buffer()
		for row in scene.budgets:
			if row.name=="manifest_bytes": row.observed=bytes.size()
			elif row.name=="output_bytes": row.observed=bytes.size()+count.payload_bytes
			elif row.name=="working_set_estimate_bytes": row.observed=unique+4*count.geometry_bytes+2*maximum+scratch+2*V.DEFAULTS.manifest_bytes+V.DEFAULTS.working_set_headroom_bytes
		var next=JSON.stringify(scene,"",true,true).to_utf8_buffer()
		if next.size()==previous: return next
		previous=next.size()
	return JSON.stringify(scene,"",true,true).to_utf8_buffer()
