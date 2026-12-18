extends RefCounted
## Stock record colors normalized to a single declared Day sample, not a weather simulator.
const Admission=preload("res://scene_json_admission.gd")
const Upload=preload("res://scene_texture_upload.gd")
const SKY="""shader_type sky;
uniform vec3 zenith : source_color;
uniform vec3 lower : source_color;
uniform vec3 horizon : source_color;
uniform vec3 sun_color : source_color;
uniform vec3 sun_direction;
uniform sampler2D sun_map : source_color, repeat_disable, filter_linear;
uniform bool has_sun_map=false;
uniform sampler2D cloud0 : source_color, repeat_enable, filter_linear_mipmap;
uniform sampler2D cloud1 : source_color, repeat_enable, filter_linear_mipmap;
uniform sampler2D cloud2 : source_color, repeat_enable, filter_linear_mipmap;
uniform sampler2D cloud3 : source_color, repeat_enable, filter_linear_mipmap;
uniform vec4 cloud_weights;
uniform float cloud_time_seconds = 0.0;
uniform vec2 scroll0;
uniform vec2 scroll1;
uniform vec2 scroll2;
uniform vec2 scroll3;
uniform vec3 tint0 : source_color = vec3(1.);
uniform vec3 tint1 : source_color = vec3(1.);
uniform vec3 tint2 : source_color = vec3(1.);
uniform vec3 tint3 : source_color = vec3(1.);
vec3 layer(vec3 base,vec4 texel,vec3 tint,float fade){
 return mix(base,texel.rgb*tint,clamp(texel.a*fade,0.,1.));
}
void sky(){
 vec3 dir=EYEDIR;
 float h=max(dir.y,0.);
 vec3 c=mix(horizon,lower,smoothstep(0.,0.24,h));
 c=mix(c,zenith,smoothstep(0.08,0.85,h));
 vec2 uv=dir.xz/(h+0.33)*0.29+vec2(0.5);
 float mask=smoothstep(0.01,0.18,h);
 c=layer(c,texture(cloud3,uv*0.67+scroll3*cloud_time_seconds),tint3,mask*cloud_weights.w);
 c=layer(c,texture(cloud2,uv*0.78+scroll2*cloud_time_seconds),tint2,mask*cloud_weights.z);
 c=layer(c,texture(cloud1,uv*0.9+scroll1*cloud_time_seconds),tint1,mask*cloud_weights.y);
 c=layer(c,texture(cloud0,uv+scroll0*cloud_time_seconds),tint0,mask*cloud_weights.x);
 float face=dot(dir,sun_direction);
 c+=sun_color*0.12*pow(max(0.,face),32.);
 if(face>0.998){
  vec3 side=normalize(cross(vec3(0.,1.,0.),sun_direction));
  vec3 up=cross(sun_direction,side);
  vec2 p=vec2(dot(dir,side),dot(dir,up))*40.+vec2(.5);
  float a=1.-smoothstep(.32,.5,length(p-.5));
  if(has_sun_map){vec4 s=texture(sun_map,p);a*=s.a;}
  c+=sun_color*a;
 }
 COLOR=c;
}
"""


# Stock BC1/BC5 chains legally stop at 2x2, while Godot's Image demands a
# complete chain for mipmapped upload. Keep every authored mip; add only 1x1.
# The block of a 1x1 level is the smallest block size the format allows, so the
# added tail is the last authored block repeated once.
static func _short_chain(data: PackedByteArray) -> Image:
	if data.size()<148 or data.slice(0,4).get_string_from_ascii()!="DDS " or data.decode_u32(4)!=124 or data.decode_u32(76)!=32 or data.decode_u32(112)!=0:
		return null
	var fourcc:=data.slice(84,88).get_string_from_ascii()
	var block:=8 if fourcc=="DXT1" else (16 if fourcc=="DXT5" else 0)
	if block==0:return null
	var h:=int(data.decode_u32(12))
	var w:=int(data.decode_u32(16))
	if w!=h or w<4 or w>4096 or w&(w-1):return null
	var extent:=128
	var levels:=0
	var n:=w
	while n>=1:
		extent+=maxi(1,(n+3)>>2)*maxi(1,(n+3)>>2)*block
		levels+=1
		n>>=1
	if levels-1!=int(data.decode_u32(28)) or data.size()!=extent-block:return null
	var payload:=data.slice(128)
	payload.append_array(data.slice(data.size()-block))
	var image:=Image.create_from_data(w,h,true,Image.FORMAT_DXT1 if block==8 else Image.FORMAT_DXT5,payload)
	return image if image!=null and not image.is_empty() else null


static func _color(rows: Dictionary,key: String,fallback: Color) -> Color:
	var row: Variant=rows.get(key)
	if not row is Array or row.size()!=3:return fallback
	return Color(float(row[0])/255.,float(row[1])/255.,float(row[2])/255.)


# Keep the same ambient/sky balance as the exterior rig without coupling
# shadow illumination to the animated sky's sampling phase. Cloud opacity
# is the shader's bounded layer weight, not a time-dependent texture probe.
static func _daylight(p: Dictionary,ambient: Color,env: Environment,weights: Vector4) -> Color:
	var weight := env.ambient_light_sky_contribution
	var energy := env.ambient_light_energy
	if p.get("game") not in ["skyrim-se-classic","skyrim-ng"] or weight <= 0.0 or energy <= 0.0: return ambient
	var base := ambient.srgb_to_linear()
	if base.get_luminance() <= 0.0: return ambient
	var sky := Color(0,0,0,0)
	for band in ["Sky-Upper","Sky-Lower","Horizon"]:
		if not p.color.has(band): return ambient
		sky += _color(p.color,band,ambient).srgb_to_linear() / 3.0
	var clear := (1.0-weights.x)*(1.0-weights.y)*(1.0-weights.z)*(1.0-weights.w)
	if p.color.has("Cloud LOD Ambient"):
		sky = sky.lerp(_color(p.color,"Cloud LOD Ambient",ambient).srgb_to_linear(),1.0-clear)
	# AMBIENT_SOURCE_COLOR scales the whole result by ambient_light_energy,
	# whereas the sky contribution is already radiance. Undo only that scale.
	var mixed := base.lerp(sky / energy, weight)
	if mixed.get_luminance() <= base.get_luminance(): return ambient
	return Color(mixed.r,mixed.g,mixed.b).linear_to_srgb()


static func _load_texture(field: Variant,pin: Callable) -> Texture2D:
	if not field is Dictionary or int(field.get("bytes",0))>16777216:return null
	var raw: PackedByteArray=pin.call(field,"weather_texture")
	var image:=Image.new()
	if str(field.path).ends_with(".png"):
		image.load_png_from_buffer(raw)
	else:
		var repaired:=_short_chain(raw)
		if repaired!=null:image=repaired
		else:image.load_dds_from_buffer(raw)
	return Upload.create(image,true) if not image.is_empty() else null


static func apply(cfg: Dictionary,pin: Callable,env: Environment,sky: Sky,sun: DirectionalLight3D,
		animated_preview: bool = false) -> Dictionary:
	var raw: PackedByteArray=pin.call(cfg,"weather")
	var parsed:=Admission.new().admit(raw,131072)
	if not parsed.ok or not parsed.value is Dictionary or parsed.value.get("schema")!="bgs-scene-exterior-weather/v1":
		return {"availability":"unavailable","reason":"weather_packet"}
	var p: Dictionary=parsed.value
	if p.get("availability")!="authored":return p
	var colors: Dictionary=p.color
	# A packet may carry atmosphere optics instead of authored sky slots. Starfield's
	# WTHR sky colours are not a daylight sky, so that producer maps the planet atmosphere
	# onto Godot's own physical sky and this branch owns the sky material.
	var physical: Dictionary=p.get("atmosphere",{}).get("godot",{})
	var sky_mode:="shader"
	if not physical.is_empty():
		sky_mode="physical"
		var physical_mat:=PhysicalSkyMaterial.new()
		physical_mat.rayleigh_coefficient=float(physical.get("rayleigh_coefficient",2.0))
		physical_mat.mie_coefficient=float(physical.get("mie_coefficient",0.005))
		physical_mat.turbidity=float(physical.get("turbidity",10.0))
		physical_mat.sun_disk_scale=float(physical.get("sun_disk_scale",1.0))
		physical_mat.energy_multiplier=float(physical.get("energy_multiplier",1.0))
		var mie: Variant=physical.get("mie_color")
		if mie is Array and mie.size()==3:
			physical_mat.mie_color=Color(mie[0],mie[1],mie[2])
			# Below the horizon the physical sky paints ground_color; the authored haze
			# colour keeps that band continuous with the fog instead of reading as black.
			physical_mat.ground_color=Color(mie[0],mie[1],mie[2])*0.8
		sky.sky_material=physical_mat
	# Keep process uptime out of capture shaders, including multi-pose jobs.
	# Only an explicitly animated live viewer opts in to a time-dependent sky.
	var seconds: Variant = p.get("cloud_time_seconds",0.0)
	if not (seconds is float or seconds is int) or not is_finite(float(seconds)) or absf(float(seconds))>86400.0:
		seconds = 0.0
	var shader:=Shader.new()
	shader.code=SKY.replace("*cloud_time_seconds)","*(cloud_time_seconds+TIME))") if animated_preview else SKY
	var mat:=ShaderMaterial.new()
	mat.shader=shader
	mat.set_shader_parameter("cloud_time_seconds",float(seconds))
	mat.set_shader_parameter("zenith",_color(colors,"Sky-Upper",Color.SKY_BLUE))
	mat.set_shader_parameter("lower",_color(colors,"Sky-Lower",Color.SKY_BLUE))
	mat.set_shader_parameter("horizon",_color(colors,"Horizon",Color.LIGHT_GRAY))
	mat.set_shader_parameter("sun_direction",sun.basis.z.normalized())
	mat.set_shader_parameter("sun_color",_color(colors,"Sun",Color.WHITE))
	var sun_tex:=_load_texture(p.get("sun"),pin)
	if sun_tex!=null:
		mat.set_shader_parameter("sun_map",sun_tex)
		mat.set_shader_parameter("has_sun_map",true)
	var weights:=Vector4.ZERO
	var visible:=[]
	var skipped:=[]
	for i in mini(p.clouds.size(),4):
		var layer: Dictionary=p.clouds[i]
		var texture:=_load_texture(layer.get("texture"),pin)
		if texture==null:
			skipped.append(layer.logical)
			continue
		mat.set_shader_parameter("cloud%d"%i,texture)
		mat.set_shader_parameter("scroll%d"%i,Vector2(layer.velocity[0],layer.velocity[1])*0.08)
		mat.set_shader_parameter("tint%d"%i,_color(layer,"color",Color.WHITE))
		weights[i]=clampf(float(layer.alpha)*0.75,0.,1.)
		visible.append(layer.logical)
	mat.set_shader_parameter("cloud_weights",weights)
	if sky_mode=="shader":
		sky.sky_material=mat
	# Ambient and reflected lighting must not change with the cloud offset.
	env.ambient_light_source=Environment.AMBIENT_SOURCE_COLOR
	env.reflected_light_source=Environment.REFLECTION_SOURCE_DISABLED
	var ambient := _color(colors,"Ambient",env.ambient_light_color)
	env.ambient_light_color = _daylight(p,ambient,env,weights) if colors.has("Ambient") else ambient
	sun.light_color=_color(colors,"Sunlight",sun.light_color)
	var fog: Dictionary=p.fog
	var lo: Variant=fog.get("Day - Near")
	var hi: Variant=fog.get("Day - Far")
	# Skyrim authors Day Near 0, so the classic preview floor starts the depth fog at
	# 4096 BU. A packet may declare its own floor: Starfield distances are metres and
	# its authored near distance is already a real start.
	var fog_floor := float(fog.get("begin_floor", 4096.0))
	var preview_begin:=0.0
	if lo!=null and hi!=null and float(hi)>float(lo):
		# Skyrim authors Day Near 0: fog starts at the camera. Starting Godot's
		# depth fog there under a fixed far plane floods near ground; the shared
		# preview floor keeps the authored far, power and max while the record's
		# own sky and fog colors carry the horizon haze.
		preview_begin = maxf(float(lo), fog_floor)
		env.fog_mode=Environment.FOG_MODE_DEPTH
		env.fog_depth_begin=preview_begin
		env.fog_depth_end=float(hi)
		env.fog_depth_curve=clampf(float(fog.get("Day - Power",1.)),0.15,4.0)
		# The authored Max is a volumetric-fog maximum, not a distance-fog density; a packet
		# may declare a preview factor so the two models do not get equated.
		env.fog_density=clampf(float(fog.get("Day - Max",1.)),0.,1.)*clampf(float(fog.get("preview_factor",1.)),0.,1.)
		env.fog_light_color=_color(colors,"Fog Far",_color(colors,"Fog Near",env.fog_light_color))
		env.fog_sky_affect=0.0
	# A packet states its own record identity; read it defensively so a producer that
	# only carries the locator still yields a receipt instead of throwing here.
	return {"availability":"authored","record":p.get("weather",{}),"editor_id":str(p.get("editor_id","")),"climate":str(p.get("climate","")),
		"selection":p.selection,"color":p.color,"fog":p.fog,"fog_begin_bu":preview_begin,"fog_units":str(p.fog.get("units","BU")),
		"ambient_sky_fill":not env.ambient_light_color.is_equal_approx(ambient),
		"ambient_rgb":[env.ambient_light_color.r,env.ambient_light_color.g,env.ambient_light_color.b],
		"degraded":p.get("degraded",{}),"atmosphere":p.get("atmosphere",{}),
		"sky":sky_mode,"clouds":visible,"skipped_clouds":skipped,"fog_preview_factor":float(fog.get("preview_factor",1.)),
		"cloud_time_seconds":float(seconds),"animated_clouds":animated_preview and sky_mode=="shader",
		"sun_texture":p.get("sun_texture") if sun_tex!=null else null,"sun_direction_source":"deterministic preview sun rig; CLMT gives timing, no absolute sun vector"}
