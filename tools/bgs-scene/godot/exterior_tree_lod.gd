extends RefCounted
const Upload=preload("res://scene_texture_upload.gd")
const Admit=preload("res://scene_json_admission.gd")
const SHADER="""shader_type spatial;
render_mode cull_disabled, unshaded, skip_vertex_transform;
uniform sampler2D atlas : source_color, filter_linear_mipmap, repeat_disable;
uniform sampler2D near_mask : filter_nearest, repeat_disable;
uniform ivec2 mask_origin;
uniform bool mask_on=false;
uniform bool overview=false;
varying vec2 atlas_uv;
varying flat vec2 cell;
varying flat float distance_bu;
void vertex(){
 vec3 center=MODEL_MATRIX[3].xyz;
 vec3 delta=CAMERA_POSITION_WORLD-center;
 vec3 right=normalize(vec3(delta.z,0.0,-delta.x)+vec3(.001,0.,0.));
 vec3 up=vec3(0.,1.,0.);
 if(overview){right=INV_VIEW_MATRIX[0].xyz;up=INV_VIEW_MATRIX[1].xyz;center.y+=length(MODEL_MATRIX[1].xyz)*0.5;}
 vec3 p=center+right*VERTEX.x*length(MODEL_MATRIX[0].xyz)+up*(VERTEX.y+(overview?0.:0.5))*length(MODEL_MATRIX[1].xyz);
 VERTEX=(VIEW_MATRIX*vec4(p,1.)).xyz;
 atlas_uv=mix(INSTANCE_CUSTOM.xy,INSTANCE_CUSTOM.zw,UV);
 cell=floor(vec2(center.x,-center.z)/4096.);
 distance_bu=length(delta.xz);
}
void fragment(){
 if(mask_on){
  ivec2 pos=ivec2(cell)-mask_origin;
  if(all(greaterThanEqual(pos,ivec2(0)))&&all(lessThan(pos,textureSize(near_mask,0)))&&texelFetch(near_mask,pos,0).r>0.5)discard;
 }
 vec4 src=texture(atlas,atlas_uv);
 float fade=overview?1.:smoothstep(2400.,5200.,distance_bu);
 if(src.a<0.45||fract(sin(dot(floor(FRAGCOORD.xy),vec2(12.9898,78.233)))*43758.5453)>fade)discard;
 ALBEDO=src.rgb*0.72;
}
"""


static func attach(parent: Node3D, bytes: PackedByteArray, pin: Callable, state: Dictionary) -> Dictionary:
	var result:=Admit.new().admit(bytes,12582912)
	if not result.ok or not result.value is Dictionary or result.value.get("schema")!="bgs-scene-tree-lod/v1":
		return {"ok":false,"reason":"tree_manifest"}
	var data: Dictionary=result.value
	if data.atlas==null:
		return {"ok":true,"instances":0,"skipped":data.skipped}
	if data.count>100000 or data.tiles.size()>1024:
		return {"ok":false,"reason":"tree_budget"}
	var image:=Image.new()
	var raw: PackedByteArray=pin.call(data.atlas,"tree_atlas")
	var rc:=image.load_png_from_buffer(raw) if str(data.atlas.path).ends_with(".png") else image.load_dds_from_buffer(raw)
	if rc!=OK:
		return {"ok":false,"reason":"tree_atlas"}
	var tex:=Upload.create(image,true)
	if tex==null:
		return {"ok":false,"reason":"tree_atlas_upload"}
	var shader:=Shader.new()
	shader.code=SHADER
	var mat:=ShaderMaterial.new()
	mat.shader=shader
	mat.set_shader_parameter("atlas",tex)
	mat.set_shader_parameter("overview",data.overview)
	state["material"]=mat
	var quad:=QuadMesh.new()
	quad.size=Vector2.ONE
	var count:=0
	for tile in data.tiles:
		var mm:=MultiMesh.new()
		mm.transform_format=MultiMesh.TRANSFORM_3D
		mm.use_custom_data=true
		mm.mesh=quad
		mm.instance_count=tile.points.size()
		var aabb:=AABB()
		for i in tile.points.size():
			var p: Array=tile.points[i]
			var dims: Array=data.species[str(int(p[3]))]
			var base:=Vector3(p[0],p[2],-p[1])
			var size:=Vector3(float(dims[0])*float(p[4]),float(dims[1])*float(p[4]),1.)
			mm.set_instance_transform(i,Transform3D(Basis.from_scale(size),base))
			mm.set_instance_custom_data(i,Color(dims[2],dims[3],dims[4],dims[5]))
			var extent:=Vector3(size.x+size.y,size.y,size.x+size.y)
			var area:=AABB(base-extent,extent*2.)
			aabb=area if i==0 else aabb.merge(area)
		mm.custom_aabb=aabb
		var node:=MultiMeshInstance3D.new()
		node.multimesh=mm
		node.material_override=mat
		node.cast_shadow=GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
		parent.add_child(node)
		count+=mm.instance_count
	return {"ok":true,"instances":count,"tiles":data.tiles.size(),"species":data.species.size(),"skipped":data.skipped}


static func update_resident(state: Dictionary, mask: ImageTexture, origin: Vector2i) -> void:
	if not state.has("material"):return
	var mat: ShaderMaterial=state.material
	mat.set_shader_parameter("near_mask",mask)
	mat.set_shader_parameter("mask_origin",origin)
	mat.set_shader_parameter("mask_on",true)
