#include "bgs_scene/scene_package.hpp"
#include "bgs_scene/missing_assets.hpp"
#include "../export/export_profile.hpp"
#include <cstdlib>
#include <windows.h>
#include <charconv>
#include <cmath>
#include <fstream>
#include <fcntl.h>
#include <io.h>
#include <iostream>
#include <iomanip>
#include <map>
#include <set>
#include <sstream>

using namespace bgs::scene;
namespace {
namespace fs=std::filesystem;
constexpr uint64_t max_exact=9007199254740991ULL;
uint64_t integer(const std::string& text,const std::string& flag,uint64_t max=max_exact,bool zero=false) {
    uint64_t n{};auto parsed=std::from_chars(text.data(),text.data()+text.size(),n);
    if(text.empty()||parsed.ec!=std::errc{}||parsed.ptr!=text.data()+text.size()||n>max||(!zero&&!n))
        throw Error("invalid_arguments","Expected a decimal integer in range",Json::Object{{"argument",flag},{"value",text}});
    return n;
}
float number(const std::string& text) {
    float n{};auto parsed=std::from_chars(text.data(),text.data()+text.size(),n,std::chars_format::general);
    if(parsed.ec!=std::errc{}||parsed.ptr!=text.data()+text.size()||text.empty()||!std::isfinite(n))
        throw Error("invalid_arguments","Expected finite binary32 matrix entry",Json::Object{{"value",text}});
    return n;
}
struct Request {
    ScenePackageLimits limits;ScenePackageContext context;
    std::vector<LitModelSpec> models;std::vector<LitInstanceSpec> instances;
    std::map<std::string,Fo4FaceGen> facegen;
    std::map<std::string,std::string> starfield_rigs;
    std::map<std::string,std::map<std::string,Mat4>> starfield_idle;
    fs::path root,cdb,out,work,source_manifest;std::vector<fs::path> protected_roots;
    std::optional<uint32_t> member_block,member_slot;
    bool oversize_model_lod{};
    std::optional<fs::path> refr_list;
    std::optional<fs::path> place_matrix_file;
    std::optional<fs::path> light_list,missing_report;
};
// Light sources and cell lighting are cell metadata, not geometry, so they arrive in their
// own text file rather than in the REFR list. Rows mirror that list's shape:
//   light <id> <refr> <ligh> <kind> <x> <y> <z> <rx> <ry> <rz> <scale> <radius> <r> <g> <b> <flags>
//   cell  file|formId|editorId|interior <v>|ambient <r> <g> <b>|directional <r> <g> <b> <rx> <ry> <rz> <fade>
//         |fog <r> <g> <b> <near> <far> <power>
// Angles are degrees, colours are 0..1 and radius is in native game units, so the emitted
// `lights`/`cell_lighting` tables are game-neutral.
void read_light_list(const fs::path& path,ScenePackageContext& context) {
    std::ifstream input(path,std::ios::binary);
    if(!input)throw Error("io_error","Cannot open the light list",Json::Object{{"path",path_to_utf8(path)}});
    std::vector<ScenePackageLight> lights;ScenePackageCellLighting cell;
    std::string line;size_t line_number=0;
    while(std::getline(input,line)) {
        ++line_number;
        const auto hash=line.find('#');if(hash!=std::string::npos)line.resize(hash);
        std::istringstream stream(line);std::vector<std::string> c;std::string token;
        while(stream>>token)c.push_back(token);
        if(c.empty())continue;
        auto at=[&](size_t i){return number(c[i]);};
        try {
            if(c[0]=="light") {
                // 17 columns is the original row; the three trailing flicker columns are
                // optional so an older list keeps working.
                if(c.size()!=17&&c.size()!=20)throw Error("invalid_arguments","A light row needs 17 or 20 columns");
                ScenePackageLight light;
                light.id=c[1];light.formId=c[2];light.base=c[3];light.kind=c[4];
                for(int k=0;k<3;++k) {
                    light.position[k]=at(size_t(5+k));
                    light.rotationDegrees[k]=at(size_t(8+k));
                    light.color[k]=at(size_t(13+k));
                }
                light.scale=at(11);light.radius=at(12);light.flags=uint64_t(at(16));
                if(c.size()==20) {
                    light.flickerPeriod=at(17);
                    light.flickerIntensity=at(18);
                    light.flickerMovement=at(19);
                }
                lights.push_back(std::move(light));
            } else if(c[0]=="cell") {
                if(c.size()<3)throw Error("invalid_arguments","A cell row needs a key and a value");
                if(c[1]=="file")cell.file=c[2];
                else if(c[1]=="formId")cell.formId=c[2];
                else if(c[1]=="editorId")cell.editorId=c[2];
                else if(c[1]=="interior")cell.interior=c[2]=="1";
                else if(c[1]=="ambient"&&c.size()==5) {
                    for(int k=0;k<3;++k)cell.ambient[k]=at(size_t(2+k));
                } else if(c[1]=="directional"&&c.size()==9) {
                    for(int k=0;k<3;++k) {
                        cell.directionalColor[k]=at(size_t(2+k));
                        cell.directionalRotation[k]=at(size_t(5+k));
                    }
                    cell.directionalFade=at(8);
                } else if(c[1]=="fog"&&c.size()==8) {
                    for(int k=0;k<3;++k)cell.fogColor[k]=at(size_t(2+k));
                    cell.fogNear=at(5);cell.fogFar=at(6);cell.fogPower=at(7);
                } else throw Error("invalid_arguments","Unknown or malformed cell light row");
            } else throw Error("invalid_arguments","Unknown light-list row");
        } catch(const Error& e) {
            throw Error(e.code(),e.what(),Json::Object{{"path",path_to_utf8(path)},
                {"line",line_number},{"detail",e.context()}});
        }
    }
    if(lights.empty())throw Error("invalid_arguments","The light list carries no light rows",
        Json::Object{{"path",path_to_utf8(path)}});
    context.has_cell_lights=true;context.lights=std::move(lights);context.cell_lighting=cell;
}
// Row-major placement for one REFR: the C++ mirror of
// scripts/starfield_ref_math.py's placement_matrix(native_dialect=True), which is
// the reading every non-starfield record path already uses. Writing it here keeps
// one formula: rotation = Rz*Ry*Rx written as-is, scale applied, translation in
// slots 3/7/11, and the final affine must keep a positive determinant.
// `--refr-list` carries rotation in RADIANS (contract): the worker roster converts the
// daemon's degrees exactly once when it writes the list. `native_placement` does no unit
// conversion at all; converting here would rotate every object twice.
Mat4 native_placement(Vec3 translation,Vec3 rotation_radians,float scale) {
    const auto cx=float(std::cos(double(rotation_radians.x))),sx=float(std::sin(double(rotation_radians.x)));
    const auto cy=float(std::cos(double(rotation_radians.y))),sy=float(std::sin(double(rotation_radians.y)));
    const auto cz=float(std::cos(double(rotation_radians.z))),sz=float(std::sin(double(rotation_radians.z)));
    const float rx[3][3]{{1,0,0},{0,cx,-sx},{0,sx,cx}},ry[3][3]{{cy,0,sy},{0,1,0},{-sy,0,cy}},rz[3][3]{{cz,-sz,0},{sz,cz,0},{0,0,1}};
    auto multiply=[](const float (&a)[3][3],const float (&b)[3][3],float (&out)[3][3]) {
        for(int i=0;i<3;++i)for(int j=0;j<3;++j){float sum=0;for(int k=0;k<3;++k)sum+=a[i][k]*b[k][j];out[i][j]=sum;}
    };
    float rzy[3][3],rotation[3][3];
    multiply(rz,ry,rzy);multiply(rzy,rx,rotation);
    Mat4 m;
    for(int i=0;i<3;++i){for(int j=0;j<3;++j)m.m[i*4+j]=scale*rotation[i][j];m.m[i*4+3]=i==0?translation.x:i==1?translation.y:translation.z;}
    const double determinant=double(m.m[0])*(double(m.m[5])*m.m[10]-double(m.m[6])*m.m[9])
        -double(m.m[1])*(double(m.m[4])*m.m[10]-double(m.m[6])*m.m[8])
        +double(m.m[2])*(double(m.m[4])*m.m[9]-double(m.m[5])*m.m[8]);
    if(!std::isfinite(determinant)||determinant<=0)
        throw Error("invalid_arguments","REFR placement requires a finite positive determinant");
    return m;
}
// One REFR per line, whitespace separated, `#` comments and blank lines skipped:
//   <instance_id> <logical_nif> <x> <y> <z> <rx> <ry> <rz> <scale>
// The caller keeps the record identity (form id, base object) in its own list; v1
// instances carry only the placement, which is what the package can describe.
void read_refr_list(const fs::path& path,std::vector<LitModelSpec>& models,std::vector<LitInstanceSpec>& instances,uint32_t max_models) {
    std::ifstream input(path,std::ios::binary);
    if(!input)throw Error("io_error","Cannot open the REFR list",Json::Object{{"path",path_to_utf8(path)}});
    std::map<std::string,std::string> model_ids;std::set<std::string> instance_ids;
    std::string line;size_t line_number=0,rows=0;
    while(std::getline(input,line)) {
        ++line_number;
        const auto hash=line.find('#');
        if(hash!=std::string::npos)line.resize(hash);
        std::istringstream stream(line);std::vector<std::string> columns;std::string cell;
        while(stream>>cell)columns.push_back(cell);
        if(columns.empty())continue;
        // Real archive paths carry spaces ("meshes/clutter/dining set/x.nif"), so the
        // NIF column is everything up to the first token that ends in .nif and the
        // seven numbers follow it.
        size_t path_end=1;
        while(path_end<columns.size()&&!(columns[path_end].size()>4&&
            columns[path_end].compare(columns[path_end].size()-4,4,".nif")==0))++path_end;
        if(path_end>=columns.size())
            throw Error("invalid_arguments","A REFR row needs a logical NIF path",
                Json::Object{{"line",line_number}});
        if(columns.size()-path_end!=8)
            throw Error("invalid_arguments","A REFR row needs eight columns after the NIF path",
                Json::Object{{"line",line_number},{"columns",int64_t(columns.size())}});
        if(path_end>1) {
            std::string joined=columns[0]+" "+columns[1];
            for(size_t k=2;k<=path_end;++k)joined+=" "+columns[k];
            std::vector<std::string> normalized;normalized.reserve(9);
            std::istringstream head(joined);std::string token;
            // Re-split the instance id from the joined path: the id never contains a
            // space, so the first token is the id and the rest is the NIF.
            head>>token;normalized.push_back(token);
            std::string rest;std::getline(head,rest);
            if(!rest.empty()&&rest.front()==' ')rest.erase(0,1);
            normalized.push_back(rest);
            for(size_t k=path_end+1;k<columns.size();++k)normalized.push_back(columns[k]);
            columns.swap(normalized);
        }
        if(!instance_ids.insert(columns[0]).second)
            throw Error("invalid_arguments","Duplicate REFR instance id",Json::Object{{"line",line_number},{"instance_id",columns[0]}});
        auto found=model_ids.find(columns[1]);
        if(found==model_ids.end()) {
            if(models.size()>=max_models)throw Error("resource_limit","A CELL list exceeds the configured distinct-NIF limit",Json::Object{{"limit",int64_t(max_models)}});
            const auto id="m"+std::to_string(models.size());
            LitModelSpec model;model.id=id;model.logical_nif=columns[1];model.root_block=0;
            models.push_back(std::move(model));found=model_ids.emplace(columns[1],id).first;
        }
        Vec3 position{number(columns[2]),number(columns[3]),number(columns[4])},
            rotation{number(columns[5]),number(columns[6]),number(columns[7])};
        const auto scale=number(columns[8]);
        if(!(scale>0))throw Error("invalid_arguments","A REFR row needs a positive scale",
            Json::Object{{"line",line_number},{"scale",scale}});
        LitInstanceSpec instance;instance.id=columns[0];instance.model_id=found->second;
        instance.transform=native_placement(position,rotation,scale);
        instances.push_back(std::move(instance));++rows;
    }
    if(!rows)throw Error("invalid_arguments","The REFR list has no rows",Json::Object{{"path",path_to_utf8(path)}});
}
// A whole-cell request can be larger than a Windows command line allows (a Starfield
// interior is 244 models / 926 instances, and one matrix is 16 tokens). The file form
// carries the same information without a parser dependency, one record per line:
//   model <model_id> <root_block> <logical_nif ... rest of line>
//   place <instance_id> <model_id> <m00> ... <m15>
// `#` starts a comment; ids are unique; a place row must name an earlier model row.
// The matrix is exactly what --place-matrix takes (row major, column vectors), so the
// caller keeps whatever placement convention it already uses.
void read_placement_file(const fs::path& path,std::vector<LitModelSpec>& models,
                         std::vector<LitInstanceSpec>& instances,uint32_t max_models,
                         uint32_t max_instances,std::map<std::string,Fo4FaceGen>& facegen,
                         std::map<std::string,std::string>& starfield_rigs,
                         std::map<std::string,std::map<std::string,Mat4>>& starfield_idle) {
    std::ifstream input(path,std::ios::binary);
    if(!input)throw Error("io_error","Cannot open the placement matrix file",Json::Object{{"path",path_to_utf8(path)}});
    std::set<std::string> model_ids,instance_ids;
    std::map<std::string,std::shared_ptr<Fo4IdlePose>> poses;
    std::string line;size_t line_number=0;
    while(std::getline(input,line)) {
        ++line_number;
        const auto hash=line.find('#');
        if(hash!=std::string::npos)line.resize(hash);
        // First two tokens, then the rest of the line (a NIF path may contain spaces).
        std::istringstream stream(line);
        std::string kind,first,second;
        if(!(stream>>kind))continue;
        if(!(stream>>first))
            throw Error("invalid_arguments","A placement row needs an id",Json::Object{{"line",line_number}});
        if(!(stream>>second))
            throw Error("invalid_arguments","A placement row needs a second field",Json::Object{{"line",line_number}});
        if(kind=="model") {
            if(models.size()>=max_models)throw Error("resource_limit","Model groups exceed the configured limit",Json::Object{{"limit",int64_t(max_models)}});
            if(!model_ids.insert(first).second)
                throw Error("invalid_arguments","Duplicate model id",Json::Object{{"line",line_number},{"model_id",first}});
            const auto root=integer(second,"model ROOT_BLOCK",UINT32_MAX-1,true);
            std::string rest;std::getline(stream,rest);
            const auto begin=rest.find_first_not_of(" \t\r");
            if(begin==std::string::npos)
                throw Error("invalid_arguments","A model row needs a logical NIF path",Json::Object{{"line",line_number},{"model_id",first}});
            rest.erase(0,begin);
            while(!rest.empty()&&(rest.back()=='\r'||rest.back()==' '||rest.back()=='\t'))rest.pop_back();
            LitModelSpec model;model.id=first;model.logical_nif=rest;model.root_block=uint32_t(root);
            models.push_back(std::move(model));
            continue;
        }
        if(kind=="idle_bone") {
            if(first.size()>16 || (!poses.contains(first)&&poses.size()>=8))
                throw Error("resource_limit","Too many distinct idle rigs");
            auto& pose=poses[first];
            if(!pose)pose=std::make_shared<Fo4IdlePose>();
            std::string bone,token;
            if(integer(second,"idle bone index",1023,true)!=pose->size() || !(stream>>std::quoted(bone)) ||
               bone.empty()||bone.size()>128||pose->contains(bone))
                throw Error("invalid_arguments","Invalid idle bone identity");
            Mat4 delta;
            for(int i=0;i<12;++i) {
                if(!(stream>>token))throw Error("invalid_arguments","Idle delta requires a 3x4 affine matrix");
                delta.m[i]=number(token);
                if(std::abs(delta.m[i])>(i%4==3?10000.f:1.001f))
                    throw Error("invalid_arguments","Idle delta exceeds rigid pose limits");
            }
            if(stream>>token)throw Error("invalid_arguments","Unexpected idle bone suffix");
            pose->emplace(std::move(bone),delta);continue;
        }
        if(kind=="idle") {
            const auto model=std::find_if(models.begin(),models.end(),[&](const auto& m){return m.id==first;});
            std::string extra;
            if(model==models.end()||!poses.contains(second)||stream>>extra)
                throw Error("invalid_arguments","Unknown idle model or rig");
            auto& actor=facegen[normalize_logical_path(model->logical_nif)];
            if(actor.idle)throw Error("invalid_arguments","Duplicate idle assignment");
            actor.idle=poses.at(second);
            continue;
        }
        // rig <model> <RACE skeleton NIF ... rest of line>
        if(kind=="rig") {
            const auto model=std::find_if(models.begin(),models.end(),[&](const auto& m){return m.id==first;});
            if(model==models.end())throw Error("invalid_arguments","Unknown actor rig model");
            std::string rest;std::getline(stream,rest);second+=rest;
            second.erase(second.find_last_not_of(" \t\r")+1);
            const auto path=normalize_logical_path(second);
            if(!path.starts_with("meshes/")||!path.ends_with(".nif"))
                throw Error("invalid_arguments","Expected a logical skeleton NIF");
            if(!starfield_rigs.emplace(normalize_logical_path(model->logical_nif),path).second)
                throw Error("invalid_arguments","Duplicate actor rig binding");
            continue;
        }
        if(kind=="sf_idle") {
            // Rig paths are the two human v5 skeletons; names may have spaces.
            const auto rig=normalize_logical_path(first);
            if(rig!="meshes/actors/human/characterassets/skeleton.nif"&&
               rig!="meshes/actors/human/characterassets/female/skeleton.nif")
                throw Error("invalid_arguments","Unsupported Starfield idle rig");
            auto& pose=starfield_idle[rig];
            std::string bone,token;
            stream.clear();stream.seekg(0);stream>>kind>>first;
            if(!(stream>>std::quoted(bone))||bone.empty()||bone.size()>127||pose.size()>=256||pose.contains(bone))
                throw Error("invalid_arguments","Invalid Starfield idle bone");
            Mat4 delta;
            for(size_t i=0;i<12;++i) {
                if(!(stream>>token))throw Error("invalid_arguments","Expected Starfield idle delta");
                delta.m[i]=number(token);
                if(std::abs(delta.m[i])>(i%4==3?2.f:1.001f))throw Error("invalid_arguments","Invalid idle delta range");
            }
            if(stream>>token)throw Error("invalid_arguments","Unexpected Starfield idle field");
            pose.emplace(std::move(bone),delta);continue;
        }
        // facegen <model> <row|rgb R G B|none> <hair-top-covered> "rig" "base" "lut"
        if(kind=="facegen") {
            const auto model=std::find_if(models.begin(),models.end(),[&](const auto& m){return m.id==first;});
            if(model==models.end())throw Error("invalid_arguments","Unknown FaceGen model");
            auto logical=normalize_logical_path(model->logical_nif);
            if(!logical.starts_with("meshes/actors/character/facegendata/facegeom/")||facegen.contains(logical))
                throw Error("invalid_arguments","Expected a unique FaceGeom model");
            Fo4FaceGen face;
            if(second=="rgb") {
                std::array<float,3> rgb{};
                for(float& v:rgb){std::string s;stream>>s;v=float(integer(s,"hair RGB",255,true))/255.f;}
                face.rgb=rgb;
            } else if(second!="none") {
                face.index=number(second);
                if(*face.index<0||*face.index>1)throw Error("invalid_arguments","Invalid CLFM remapping index");
            }
            std::string extra,covered;
            stream>>covered;face.hair_top_covered=integer(covered,"hair top covered",1,true)!=0;
            if(!(stream>>std::quoted(face.skeleton)>>std::quoted(face.base)>>std::quoted(face.lut))||stream>>extra)
                throw Error("invalid_arguments","Expected skeleton, base and lookup paths");
            auto validate=[](std::string& path,std::string_view prefix,std::string_view suffix){
                if(path.empty())return;
                path=normalize_logical_path(path);
                if(!path.starts_with(prefix)||!path.ends_with(suffix))throw Error("invalid_arguments","Invalid FaceGen asset kind");
            };
            validate(face.skeleton,"meshes/",".nif");validate(face.lut,"textures/",".dds");
            if(face.base.ends_with(".bgsm"))validate(face.base,"materials/",".bgsm");
            else validate(face.base,"textures/",".dds");
            facegen.emplace(logical,std::move(face));continue;
        }
        if(kind=="place") {
            if(instances.size()>=max_instances)throw Error("resource_limit","Instance groups exceed the configured limit",Json::Object{{"limit",int64_t(max_instances)}});
            if(!model_ids.contains(second))
                throw Error("invalid_arguments","A place row names an unknown model",
                    Json::Object{{"line",line_number},{"instance_id",first},{"model_id",second}});
            if(!instance_ids.insert(first).second)
                throw Error("invalid_arguments","Duplicate instance id",Json::Object{{"line",line_number},{"instance_id",first}});
            LitInstanceSpec instance;instance.id=first;instance.model_id=second;
            for(auto& value:instance.transform.m) {
                std::string token;
                if(!(stream>>token))
                    throw Error("invalid_arguments","A place row needs sixteen matrix numbers",
                        Json::Object{{"line",line_number},{"instance_id",first}});
                value=number(token);
            }
            std::string extra;
            if(stream>>extra)
                throw Error("invalid_arguments","A place row carries more than sixteen matrix numbers",
                    Json::Object{{"line",line_number},{"instance_id",first}});
            instances.push_back(std::move(instance));
            continue;
        }
        throw Error("invalid_arguments","Unknown placement row kind",Json::Object{{"line",line_number},{"kind",kind}});
    }
    if(models.empty())throw Error("invalid_arguments","The placement matrix file has no model rows",Json::Object{{"path",path_to_utf8(path)}});
    if(instances.empty())throw Error("invalid_arguments","The placement matrix file has no place rows",Json::Object{{"path",path_to_utf8(path)}});
}
Request parse(const std::vector<std::string>& args) {
    Request r;std::set<std::string> seen;
    std::map<std::string,std::pair<uint64_t*,std::string>> bytes{
        {"--max-source-file-bytes",{&r.limits.max_source_file_bytes,"source_file_bytes"}},
        {"--max-scene-input-bytes",{&r.limits.scene.max_unique_input_bytes,"unique_input_bytes"}},
        {"--max-scene-geometry-bytes",{&r.limits.scene.max_unique_geometry_bytes,"geometry_bytes"}},
        {"--max-object-input-bytes",{&r.limits.scene.object_limits.max_input_bytes,"object_input_bytes"}},
        {"--max-object-geometry-bytes",{&r.limits.scene.object_limits.max_geometry_bytes,"object_geometry_bytes"}},
        {"--max-textures",{&r.limits.max_textures,"textures"}},
        {"--max-decoded-texture-bytes",{&r.limits.max_decoded_texture_bytes,"decoded_texture_bytes"}},
        {"--max-decode-scratch-bytes",{&r.limits.max_decode_scratch_bytes,"decode_scratch_bytes"}},
        {"--max-manifest-bytes",{&r.limits.max_manifest_bytes,"manifest_bytes"}},
        {"--max-output-bytes",{&r.limits.max_output_bytes,"output_bytes"}},
        {"--max-working-set-estimate-bytes",{&r.limits.max_working_set_estimate_bytes,"working_set_estimate_bytes"}},
        {"--working-set-headroom-bytes",{&r.limits.working_set_headroom_bytes,"working_set_headroom_bytes"}}};
    std::map<std::string,std::pair<uint32_t*,std::string>> counts{
        {"--max-scene-models",{&r.limits.scene.max_models,"models"}},
        {"--max-scene-instances",{&r.limits.scene.max_instances,"instances"}},
        {"--max-scene-draws",{&r.limits.scene.max_draws,"draws"}},
        {"--max-object-surfaces",{&r.limits.scene.object_limits.max_surfaces,"object_surfaces"}}};
    for(size_t i=1;i<args.size();++i) {
        const auto flag=args[i];
        auto take=[&]()->const std::string&{if(++i>=args.size())throw Error("invalid_arguments","Missing option value",Json::Object{{"argument",flag}});return args[i];};
        if(flag=="--model") {
            if(r.models.size()>=r.limits.scene.max_models)throw Error("resource_limit","Model groups exceed the configured limit",Json::Object{{"limit",int64_t(r.limits.scene.max_models)}});
            LitModelSpec m;m.id=take();m.logical_nif=take();m.root_block=uint32_t(integer(take(),flag,UINT32_MAX-1,true));r.models.push_back(std::move(m));continue;
        }
        if(flag=="--place-matrix") {
            if(r.instances.size()>=r.limits.scene.max_instances)throw Error("resource_limit","Instance groups exceed the configured limit",Json::Object{{"limit",int64_t(r.limits.scene.max_instances)}});
            LitInstanceSpec p;p.id=take();p.model_id=take();for(auto& n:p.transform.m)n=number(take());r.instances.push_back(std::move(p));continue;
        }
        if(flag=="--protected-root"){r.protected_roots.push_back(fs::absolute(path_from_utf8(take())));continue;}
        if(flag=="--refr-list"){if(!seen.insert(flag).second)throw Error("invalid_arguments","Duplicate option",Json::Object{{"argument",flag}});r.refr_list=fs::absolute(path_from_utf8(take()));continue;}
        if(flag=="--place-matrix-file"){if(!seen.insert(flag).second)throw Error("invalid_arguments","Duplicate option",Json::Object{{"argument",flag}});r.place_matrix_file=fs::absolute(path_from_utf8(take()));continue;}
        if(flag=="--light-list"){if(!seen.insert(flag).second)throw Error("invalid_arguments","Duplicate option",Json::Object{{"argument",flag}});r.light_list=fs::absolute(path_from_utf8(take()));continue;}
        if(!seen.insert(flag).second)throw Error("invalid_arguments","Duplicate option",Json::Object{{"argument",flag}});
        if(flag=="--json")continue;
        if(flag=="--oversize-model-lod"){r.oversize_model_lod=true;continue;}
        if(auto b=bytes.find(flag);b!=bytes.end()){*b->second.first=integer(take(),flag);r.context.caller_limit_names.push_back(b->second.second);continue;}
        if(auto c=counts.find(flag);c!=counts.end()){*c->second.first=uint32_t(integer(take(),flag,UINT32_MAX));r.context.caller_limit_names.push_back(c->second.second);continue;}
        if(flag=="--game"){const auto& g=take();if(g!="starfield"&&g!="fallout4"&&g!="skyrim-se-classic"&&g!="skyrim-ng")throw Error("unsupported_game","Unknown scene adapter id",Json::Object{{"game",g}});r.context.game=g;}
        else if(flag=="--root")r.root=fs::absolute(path_from_utf8(take()));
        else if(flag=="--cdb")r.cdb=fs::absolute(path_from_utf8(take()));
        else if(flag=="--out")r.out=fs::absolute(path_from_utf8(take()));
        else if(flag=="--collect-missing")r.missing_report=fs::absolute(path_from_utf8(take()));
        else if(flag=="--work-root")r.work=fs::absolute(path_from_utf8(take()));
        else if(flag=="--source-manifest")r.source_manifest=fs::absolute(path_from_utf8(take()));
        else if(flag=="--dataset-id")r.context.dataset_id=take();
        else if(flag=="--revision")r.context.revision=integer(take(),flag);
        else if(flag=="--member-block")r.member_block=uint32_t(integer(take(),flag,UINT32_MAX-1,true));
        else if(flag=="--member-slot")r.member_slot=uint32_t(integer(take(),flag,0,true));
        else throw Error("invalid_arguments","Unknown option; only matrix placement is supported",Json::Object{{"argument",flag}});
    }
    for(const char* flag:{"--game","--root","--work-root"})
        if(!seen.contains(flag))throw Error("invalid_arguments","Required option missing",Json::Object{{"argument",flag}});
    if(!r.missing_report)for(const char* flag:{"--out","--source-manifest","--dataset-id","--revision"}) {
        if(!seen.contains(flag))throw Error("invalid_arguments","Required option missing",Json::Object{{"argument",flag}});
    }
    // The explicit material CDB is a starfield-only source; every other adapter
    // declares its material origin itself (NIF texture set / BGSM), so passing
    // --cdb there is a caller error rather than a silently ignored option.
    if(r.context.game=="starfield") {
        if(!seen.contains("--cdb"))throw Error("invalid_arguments","Required option missing",Json::Object{{"argument","--cdb"}});
    } else if(seen.contains("--cdb")) {
        throw Error("unsupported_arguments","--cdb is not accepted by non-starfield adapters",
            Json::Object{{"game",r.context.game}});
    }
    // A CELL roster switches model/instance construction to one REFR row per line,
    // so a whole interior arrives as data instead of a repeated argv fan-out.
    if(r.refr_list) {
        if(!r.models.empty()||!r.instances.empty())
            throw Error("invalid_arguments","--refr-list cannot be combined with --model/--place-matrix");
        read_refr_list(*r.refr_list,r.models,r.instances,r.limits.scene.max_models);
    }
    // The file form exists for cells whose argv would exceed the Windows command line.
    if(r.place_matrix_file) {
        if(!r.models.empty()||!r.instances.empty()||r.refr_list)
            throw Error("invalid_arguments",
                "--place-matrix-file cannot be combined with --refr-list or --model/--place-matrix");
        read_placement_file(*r.place_matrix_file,r.models,r.instances,
                            r.limits.scene.max_models,r.limits.scene.max_instances,r.facegen,r.starfield_rigs,r.starfield_idle);
        if((!r.starfield_rigs.empty()||!r.starfield_idle.empty())&&r.context.game!="starfield")
            throw Error("unsupported_arguments","rig rows require starfield");
        if(r.context.game=="fallout4") {
            for(auto& [path,actor]:r.facegen)if(actor.idle&&actor.skeleton.empty())
                actor.skeleton="meshes/actors/character/characterassets/skeleton.nif";
        } else if(!r.facegen.empty()) {
            if(r.context.game!="skyrim-ng"&&r.context.game!="skyrim-se-classic")
                throw Error("unsupported_arguments","idle inputs require Fallout 4 or Skyrim SE");
            for(const auto& [path,actor]:r.facegen)
                if(!actor.idle||!actor.base.empty()||!actor.lut.empty()||actor.rgb||actor.index||actor.hair_top_covered)
                    throw Error("unsupported_arguments","facegen rows require fallout4");
        }
    }    // A member selection picks one geometry block out of the CDB-driven external
    // mesh; the NIF-embedded adapters always load their whole NIF.
    if(r.context.game!="starfield"&&r.member_block.has_value())
        throw Error("unsupported_arguments","--member-block is a starfield geometry selection",
            Json::Object{{"game",r.context.game}});
    // All numeric, identity, relationship and matrix admission precedes source IO.
    validate_scene_package_limits(r.limits);validate_lit_scene_request(r.models,r.instances,r.limits.scene);
    if(!r.missing_report) {
        const LitModelSpec d{r.context.dataset_id,"meshes/dataset.nif",0};const LitInstanceSpec p{"dataset",r.context.dataset_id,Mat4{}};
        validate_lit_scene_request(std::span(&d,1),std::span(&p,1));
    }
    if(r.oversize_model_lod&&(r.models.size()!=1||r.member_block||r.missing_report))
        throw Error("invalid_arguments","--oversize-model-lod requires one isolated model, not a scan or member selection");
    if(r.member_block.has_value()!=r.member_slot.has_value()||
        (r.member_block&&(r.models.size()!=1||r.instances.size()!=1||r.instances.front().transform.m!=identity_matrix().m)))
        throw Error("invalid_arguments","Use --member-block with --member-slot 0, one model and one identity preview placement");
    return r;
}
fs::path executable() {
    std::wstring buffer(32768,L'\0');const auto size=GetModuleFileNameW(nullptr,buffer.data(),DWORD(buffer.size()));
    if(!size||size>=buffer.size())throw Error("io_error","Cannot identify actual exporter executable");buffer.resize(size);return fs::path(buffer);
}
Json envelope(bool ok,Json data,Json error=nullptr) {return Json::Object{{"ok",ok},{"command","export-scene-package"},{"data",std::move(data)},{"error",std::move(error)}};}
int scan_missing(const Request& r,const fs::path& exe) {
    auto protected_paths=r.protected_roots;
    protected_paths.insert(protected_paths.end(),{r.root,exe});
    if(!r.cdb.empty())protected_paths.push_back(r.cdb);
    for(const auto* p:{&r.out,&r.source_manifest})if(!p->empty())protected_paths.push_back(*p);
    for(const auto* p:{&r.refr_list,&r.place_matrix_file,&r.light_list})if(*p)protected_paths.push_back(**p);
    validate_scene_package_destination(r.work,*r.missing_report,protected_paths);
    FrozenRootProvider provider(r.root,r.limits.max_source_file_bytes);
    const auto contains=[&](std::string_view path){return provider.contains(path);};
    MissingAssetReport report;
    if(r.context.game=="starfield") {
        FrozenRootProvider cdb_provider(r.cdb.parent_path(),r.limits.max_source_file_bytes);
        const auto cdb_name=path_to_utf8(r.cdb.filename());
        const auto cdb=cdb_provider.contains(cdb_name)?cdb_provider.read(cdb_name):std::shared_ptr<const FileData>{};
        report=collect_starfield_missing_assets(provider,cdb.get(),r.models,r.limits.scene.object_limits,
            r.member_block,contains,cdb?std::string{}:"materials/"+cdb_name,r.starfield_rigs);
    } else report=collect_classic_missing_assets(provider,r.context.game,r.models,r.limits.scene.object_limits,
                                                 contains,r.facegen);
    const auto text=report.data.dump()+"\n";
    if(text.size()>r.limits.max_manifest_bytes||text.size()>MAXDWORD)
        throw Error("resource_limit","Missing-assets report exceeds manifest budget");
    // Exclusive ownership, no replacing an existing file even if one appeared
    // between destination validation and publication.
    HANDLE file=CreateFileW(r.missing_report->c_str(),GENERIC_WRITE|DELETE,0,nullptr,CREATE_NEW,
                            FILE_ATTRIBUTE_NORMAL|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    if(file==INVALID_HANDLE_VALUE)throw Error("io_error","Could not create missing-assets report");
    DWORD written{};
    const bool ok=WriteFile(file,text.data(),static_cast<DWORD>(text.size()),&written,nullptr)&&written==text.size();
    if(!ok){FILE_DISPOSITION_INFO remove{TRUE};SetFileInformationByHandle(file,FileDispositionInfo,&remove,sizeof remove);}
    CloseHandle(file);
    if(!ok)throw Error("io_error","Could not write complete missing-assets report");
    std::cout<<envelope(true,std::move(report.data)).dump()<<"\n";
    return report.complete?0:3;
}
}
int wmain(int argc,wchar_t** argv) {
    const auto* profile=std::getenv("BGS_SCENE_EXPORT_PROFILE");
    export_profile::Command measured(profile&&std::string_view(profile)=="1");
    _setmode(_fileno(stdout),_O_BINARY);SetErrorMode(SEM_FAILCRITICALERRORS|SEM_NOGPFAULTERRORBOX|SEM_NOOPENFILEERRORBOX);
    try {
        std::vector<std::string> args;for(int i=1;i<argc;++i)args.push_back(wide_to_utf8(argv[i]));
        if(args.size()==1&&(args[0]=="help"||args[0]=="--help")) {
            std::cout<<envelope(true,Json::Object{{"schema","bgs-scene-cpu-package/v1"},{"placement","matrix-only; row-major column vectors, affine positive determinant"},
                {"usage","export-scene-package --game starfield|fallout4|skyrim-se-classic|skyrim-ng --root ROOT [--cdb FILE required for starfield, rejected otherwise] --model ID LOGICAL_NIF ROOT_BLOCK --place-matrix INSTANCE MODEL M00 ... M33 [repeat groups] | --refr-list FILE | --place-matrix-file FILE --out NEW_DIR --work-root OWNED_ROOT --dataset-id ID --revision N --source-manifest FILE [--protected-root ROOT] [--max-scene-models N] [--max-scene-instances N] [--max-scene-draws N] [--max-scene-input-bytes N] [--max-scene-geometry-bytes N] [--max-object-surfaces N] [--max-object-input-bytes N] [--max-object-geometry-bytes N] [--max-source-file-bytes N] [--max-textures N] [--max-decoded-texture-bytes N] [--max-decode-scratch-bytes N] [--max-manifest-bytes N] [--max-output-bytes N] [--max-working-set-estimate-bytes N] [--working-set-headroom-bytes N] [--json]"},
                {"collect_missing","--collect-missing NEW_JSON beneath --work-root; no package; exit 0=complete, 3=missing, 2=error"},
                 {"collect_missing_games",Json::Array{"starfield","fallout4","skyrim-se-classic","skyrim-ng"}},
                 {"starfield_rig_v1","--place-matrix-file: rig MODEL SKELETON_NIF"},
                 {"starfield_idle_v1","--place-matrix-file: sf_idle SKELETON_NIF BONE 3x4"},
                 {"oversize_model_lod_fallback","--oversize-model-lod: isolated model only; highest-detail geometry without texture pages"},
                 {"fo4_facegen_v1","--place-matrix-file: facegen MODEL (none|INDEX|rgb R G B) HAIR_TOP_COVERED \"SKELETON\" \"BASE\" \"LUT\""},
                 {"fo4_idle_v1","--place-matrix-file: idle_bone RIG INDEX NAME 3x4; idle MODEL RIG"},
                 {"tes5_idle_v1","--place-matrix-file: idle_bone RIG INDEX NAME 3x4; idle MODEL RIG"},
                 {"non_starfield_domain","geometry plus the surface NIF embedded slot-0 diffuse; no separate material source, an empty shading-frame stream, and ROOT_BLOCK 0 selects the whole NIF"}}).dump()<<"\n";return 0;
        }
        if(args.empty()||args[0]!="export-scene-package")throw Error("invalid_arguments","Expected export-scene-package or help");
        auto r=parse(args);const auto exe=executable();
        if(r.missing_report)return scan_missing(r,exe);
        if(r.light_list)read_light_list(*r.light_list,r.context);
        const bool starfield=r.context.game=="starfield";
        std::vector<fs::path> protected_paths=r.protected_roots;
        protected_paths.insert(protected_paths.end(),{r.root,r.source_manifest,exe});
        if(starfield)protected_paths.push_back(r.cdb);
        validate_scene_package_destination(r.work,r.out,protected_paths);
        const auto source_pin=pin_scene_package_file(r.source_manifest,r.limits.max_manifest_bytes);
        const auto exe_pin=pin_scene_package_file(exe,max_exact);
        r.context.producer_source_manifest_sha256=source_pin.sha256;r.context.producer_executable_sha256=exe_pin.sha256;
        FrozenRootProvider provider(r.root,r.limits.max_source_file_bytes);r.context.frozen_root=provider.root();
        LitExportLoadPolicy policy{r.limits.max_working_set_estimate_bytes,r.limits.working_set_headroom_bytes,
            r.limits.max_manifest_bytes,r.limits.max_decode_scratch_bytes,r.limits.max_source_file_bytes};
        // The published CPU package is consumed through typed bindings only, so
        // this one caller may take the compact per-request projection instead of
        // the full inspection replay tree. Public API/diagnostic callers below
        // leave this false and keep the complete single-batch evidence.
        policy.package_only=starfield;
        policy.facegen=std::move(r.facegen);
        policy.starfield_rigs=std::move(r.starfield_rigs);
        policy.starfield_idle=std::move(r.starfield_idle);
        policy.oversize_model_lod=r.oversize_model_lod;
        // Only the starfield adapter reads a separate material CDB; the other
        // adapters take geometry and material from each surface NIF.
        LitExportScene scene;
        if(starfield) {
            FrozenRootProvider cdb_provider(r.cdb.parent_path(),r.limits.max_source_file_bytes);
            const auto cdb=[&] {
                export_profile::Scope phase(export_profile::Phase::input_io);
                return cdb_provider.read(path_to_utf8(r.cdb.filename()));
            }();
            scene=r.member_block?
                load_starfield_lit_member_scene_for_export(provider,*cdb,r.models,r.instances,r.limits.scene,policy,*r.member_block):
                load_starfield_lit_scene_for_export(provider,*cdb,r.models,r.instances,r.limits.scene,policy);
        } else {
            scene=load_non_starfield_lit_scene_for_export(provider,r.context.game,r.models,r.instances,r.limits.scene,policy);
        }
        const auto receipt=write_scene_package(scene,r.context,r.limits,r.out,protected_paths);
        auto data=Json::Object{{"scene",Json::Object{{"path",path_to_utf8(receipt.scene_path)},{"bytes",receipt.scene_bytes},{"sha256",receipt.scene_sha256}}},
            {"dataset_id",r.context.dataset_id},{"revision",r.context.revision},{"game",r.context.game},
            {"counts",receipt.counts},{"budgets",receipt.budgets},
        // A cell roster keeps going when one model cannot be projected; the receipt
        // names every skipped model so the gap is auditable.
        {"skipped",Json::Array([&]{Json::Array out;for(const auto& s:scene.scene.skipped)out.push_back(s);return out;}())},
        // A projected model can still have degraded: each admitted note names the NIF
        // and what the projection approximated, so a degradation is a recorded
        // decision on the receipt rather than a silent loss.
        {"accepted_approximations",Json::Array([&]{Json::Array out;
            for(const auto& model:scene.scene.models)
                for(const auto& note:model.asset->base.unconsumed_features)
                    out.push_back(model.spec.logical_nif+":"+note);
            return out;}())},
            {"scope","CPU-only package publication; Godot adoption/capture not established"}};
        Json::Array unsupported_features;
        std::set<const LitAsset*> described;
        for(const auto& model:scene.scene.models)
            if(model.asset->export_retention&&described.insert(model.asset.get()).second)
                for(const auto& note:model.asset->export_retention->unsupported_features)
                    unsupported_features.push_back(Json::Object{{"logical_nif",model.spec.logical_nif},{"feature",note}});
        if(!unsupported_features.empty())data["unsupported_features"]=std::move(unsupported_features);
        if(!starfield)data["material_origin"]=Json::Object{{"mode","surface-nif-embedded-lighting"},
            {"expression","single-layer-v1"},{"cdb_source_id","absent: this adapter has no separate material source"},
            {"shading_frames","empty stream: packed BS100 normal/tangent lanes are not decoded yet, so normal output is a flat geometric normal, not authored tangent space"},
            {"lighting","geometry plus the NIF texture set under default single-layer shading; not a full PBR authoring replacement"}};
        std::cout<<envelope(true,std::move(data)).dump()<<"\n";return 0;
    }catch(const Error& e){std::cout<<envelope(false,nullptr,Json::Object{{"code",e.code()},{"message",e.what()},{"context",e.context()}}).dump()<<"\n";return 2;
    }catch(const std::exception& e){std::cout<<envelope(false,nullptr,Json::Object{{"code","io_error"},{"message",e.what()}}).dump()<<"\n";return 2;}
}
