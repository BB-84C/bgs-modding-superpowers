#include "detail.hpp"
#include "bgs_scene/fo4_precombined.hpp"
#include <functional>
#include <iomanip>
#include <set>
#include <sstream>
#include <tuple>
#include <type_traits>

namespace bgs::scene::assets {
namespace {
struct Block { std::string type;size_t offset{},size{}; };
struct Object {
    bool av{},node{},shape{},hidden{};std::string name;Mat4 local;
    std::vector<uint32_t> children;size_t shape_index{};
    // The skin binding of a shape lives in the skin block it names, not in the
    // shape's own bytes, and the block may follow the shape in file order.
    uint32_t skin_ref{no_ref};
};
// How one vertex stream is laid out: shared by the shape's inline data and by a
// skin partition's vertex buffer so the two decoders cannot drift apart.
// BSVertexData appends the skin lanes after the vertex colour and before the eye
// data (nif.xml): four hfloat weights then four byte bone indices, only when the
// descriptor declares flag 0x40. Without them a skinned FO4 shape's stride ends up
// twelve bytes past the standard attributes and the shape is only drawn where its
// own part space put it.
struct VertexLayout {
    uint32_t stride{},position_size{},uv_offset{},normal_offset{},tangent_offset{};
    uint32_t skin_weights_offset{},skin_indices_offset{};
    bool f32_position{},shading_frames{},has_uv{true},skin_lanes{};
};
// Inverse of an affine transform (row-major, column vectors): the upper 3x3 inverted
// by cofactors and the translation negated through it. NIF transforms are T*R*S with
// a uniform scale, so the general affine form is all this ever sees; a singular matrix
// is reported instead of producing infinities.
bool invert_affine(const Mat4& in,Mat4& out) {
    const double a=in.m[0],b=in.m[1],c=in.m[2],d=in.m[4],e=in.m[5],f=in.m[6],
        g=in.m[8],h=in.m[9],i=in.m[10];
    const double det=a*(e*i-f*h)-b*(d*i-f*g)+c*(d*h-e*g);
    if(!std::isfinite(det)||std::abs(det)<1e-9)return false;
    const double adj[9]={e*i-f*h,c*h-b*i,b*f-c*e,f*g-d*i,a*i-c*g,c*d-a*f,d*h-e*g,b*g-a*h,a*e-b*d};
    const double tx=in.m[3],ty=in.m[7],tz=in.m[11];
    for(int row=0;row<3;++row) {
        for(int column=0;column<3;++column)out.m[row*4+column]=float(adj[row*3+column]/det);
        const double x=out.m[row*4+0],y=out.m[row*4+1],z=out.m[row*4+2];
        out.m[row*4+3]=float(-(x*tx+y*ty+z*tz));
    }
    out.m[12]=out.m[13]=out.m[14]=0;out.m[15]=1;
    for(auto v:out.m)if(!std::isfinite(v))return false;
    return true;
}
struct Parser {
    const FileData& file;Reader header;NifDialect dialect;NifProfile profile;
    std::vector<Block> blocks;std::vector<std::string> strings;
    std::vector<Object> objects;std::vector<uint32_t> roots;
    Nif out;Json table=Json::array(),string_table=Json::array(),node_table=Json::array(),shader_table=Json::array();
    // NiSkinInstance block -> {data, partition, skin transform}; resolved after the
    // whole block table is read because the skin block can follow its shape.
    std::map<uint32_t,std::array<uint32_t,3>> skin_instances;
    std::vector<uint32_t> pending_skinned_shapes;
    // FO4 keeps skinning beside the shape instead of in an NiSkinInstance: the shape
    // names a BSSkin::Instance, which names a BSSkin::BoneData and the bone nodes in
    // that order. The bind pose is the projection this reader draws, so the lanes and
    // the bone transforms are collected during the block walk and applied in one
    // deferred pass, once every node's model-space transform is known.
    struct SkinLanes {
        std::vector<std::array<float,4>> weights;
        std::vector<std::array<uint8_t,4>> bones;
    };
    std::map<uint32_t,std::vector<uint32_t>> fo4_skin_bones;   // BSSkin::Instance -> bone blocks
    std::map<uint32_t,uint32_t> fo4_skin_data;                 // BSSkin::Instance -> BSSkin::BoneData
    std::map<uint32_t,std::vector<Mat4>> fo4_bone_data;        // BSSkin::BoneData -> bone transforms
    std::map<size_t,SkinLanes> fo4_skin_lanes;                 // shape index -> authored lanes
    std::vector<size_t> pending_fo4_skinned_shapes;
    // FaceGen keeps position and bitangent X in its own float4 buffer. UV,
    // normal/tangent bytes and triangles still live in NiSkinPartition.
    std::map<uint32_t,std::span<const uint8_t>> dynamic_positions;
    std::map<uint32_t,std::vector<uint32_t>> skin_bones;
    // Shapes whose object-LOD vertex descriptor carries the xLODGen colour lane.
    std::vector<uint32_t> object_lod_ignored_vertex_colors;
    bool lodgen_export{};
    // A classic NiTriShape holds a reference to its separate NiTriShapeData block,
    // which can follow it, so the geometry is resolved after the block table.
    std::map<size_t,uint32_t> classic_data_ref;
    std::vector<uint32_t> pending_classic_shapes;
    struct TextureSet { Json slots,fields;std::string diffuse,normal,glow,gradient; };
    std::set<uint32_t> classic_glow_shaders,classic_own_emit_shaders;
    std::vector<std::optional<TextureSet>> texture_sets;
    std::vector<uint32_t> inline_texture_refs;
    std::vector<bool> texture_set_admitted;
    explicit Parser(const FileData& f,NifDialect dialect_id):file(f),header(f.bytes,"NIF header"),dialect(dialect_id),profile(nif_profile(dialect_id)){}
    uint32_t ref(Reader& r,size_t base,std::string_view field) {
        auto at=base+r.offset();auto v=r.u32();
        if(v!=no_ref&&v>=blocks.size())fail("malformed_input",field,at,"NIF reference exceeds block table");return v;
    }
    std::string name(Reader& r,size_t base,uint32_t* raw_index=nullptr) {
        auto at=base+r.offset();auto v=r.u32();if(raw_index)*raw_index=v;if(v==no_ref)return {};
        if(v>=strings.size())fail("malformed_input","string ref",at,"NIF string index exceeds table");return strings[v];
    }
    Json net(Reader& r,size_t base,Object& object,uint32_t block,Json* fields=nullptr,std::vector<uint32_t>* extra_refs=nullptr) {
        auto name_at=base+r.offset();uint32_t name_index{};object.name=name(r,base,&name_index);
        auto count_at=base+r.offset();auto n=r.u32();count(r,n,4,"extra data refs");auto extras=Json::array();auto extras_at=base+r.offset();
        for(uint32_t i=0;i<n;++i) {
            const auto extra=ref(r,base,"extra data ref");extras.push_back(extra);
            if(extra_refs)extra_refs->push_back(extra);
        }
        auto controller_at=base+r.offset();auto controller=ref(r,base,"controller");
        if(fields) {
            fields->push_back(Json::Object{{"name","nameIndex"},{"source_offset",name_at},{"width",4},{"value",name_index}});
            fields->push_back(Json::Object{{"name","numExtraData"},{"source_offset",count_at},{"width",4},{"value",n}});
            fields->push_back(Json::Object{{"name","extraData"},{"source_offset",extras_at},{"width",size_t(n)*4},{"value",extras}});
            fields->push_back(Json::Object{{"name","controller"},{"source_offset",controller_at},{"width",4},{"value",std::bit_cast<int32_t>(controller)}});
        }
        if(controller!=no_ref)feature(out.unsupported,"NIF controller on block "+std::to_string(block));
        return Json::Object{{"name",object.name},{"extra_data_refs",std::move(extras)},{"controller",controller}};
    }
    Json av(Reader& r,const Block& b,Object& o,uint32_t block,std::vector<uint32_t>* extra_refs=nullptr) {
        o.av=true;auto j=net(r,b.offset,o,block,nullptr,extra_refs);auto flags=r.u32();size_t transform_offset=b.offset+r.offset();
        Vec3 t{finite(r),finite(r),finite(r)};std::array<float,9> rotation{};for(auto& v:rotation)v=finite(r);float scale=finite(r);
        o.local=make_nif_transform(t,rotation,scale);auto collision=ref(r,b.offset,"collision");
        if(collision!=no_ref)feature(out.unconsumed,"opaque collision/physics dependency at block "+std::to_string(collision));
        if(flags&1)o.hidden=true;
        auto rot=Json::array();for(auto v:rotation)rot.push_back(v);
        j["flags"]=flags;j["collision"]=collision;j["transform"]=Json::Object{{"source_offset",transform_offset},{"translation",vector_json(t)},{"rotation_row_major",std::move(rot)},{"scale",scale},{"local_matrix",matrix_json(o.local)}};
        return j;
    }
    void read_table() {
        if(file.bytes.size()>32*1024*1024)fail("resource_limit","NIF",0,"NIF exceeds representation budget");
        constexpr std::string_view line="Gamebryo File Format, Version 20.2.0.7\n";
        if(header.string(line.size())!=line)fail("unsupported_format","NIF header",0,"Only NIF 20.2.0.7 is covered");
        if(header.u32()!=0x14020007||header.u8()!=1||header.u32()!=12)fail("unsupported_format","NIF version",line.size(),"Requires little-endian NIF 20.2.0.7 user version 12");
        auto n=header.u32();count(header,n,6,"block count");
        // The BS version in the stream selects the decoder, not the caller's game id:
        // the classic line ships both a BS100 (BSTriShape) and a BS83 (NiTriShape with a
        // separate data block) dialect, and both are 20.2.0.7 user version 12.
        {
            const auto declared=header.u32();
            if(declared==profile.bs_version) {
                // same dialect as the caller asked for
            } else if(profile.embedded_material&&declared==classic_le_profile.bs_version) {
                profile=classic_le_profile;
            } else if(profile.embedded_material&&declared==classic_profile.bs_version) {
                profile=classic_profile;
            } else {
                fail("unsupported_format","NIF BS version",header.offset()-4,"NIF stream does not match the explicitly selected dialect");
            }
        }
        auto exports=Json::array();
        for(unsigned i=0;i<profile.export_strings;++i) {
            const auto length=header.u8();const auto bytes=header.bytes(length);
            constexpr std::string_view generator="LODGen ";
            if(i==0&&profile.bs_version==100&&bytes.size()>=generator.size())
                lodgen_export=std::equal(generator.begin(),generator.end(),bytes.begin());
            exports.push_back(hex(bytes));
        }
        auto type_count=header.u16();count(header,type_count,4,"block types",65535);std::vector<std::string> types;
        for(unsigned i=0;i<type_count;++i)types.push_back(header.sized_string());
        count(header,n,6,"block indexes and sizes");std::vector<uint16_t> indexes;indexes.reserve(n);
        for(uint32_t i=0;i<n;++i){auto index=header.u16();if(index>=types.size())fail("malformed_input","block type index",header.offset()-2,"Unknown block type index");indexes.push_back(index);}
        std::vector<uint32_t> sizes;sizes.reserve(n);size_t total=0;
        for(uint32_t i=0;i<n;++i){auto size=header.u32();if(size>file.bytes.size()-std::min(total,file.bytes.size()))fail("malformed_input","block sizes",header.offset()-4,"Block sizes exceed input");total+=size;sizes.push_back(size);}
        auto sc=header.u32(),max_length=header.u32();count(header,sc,4,"string count");strings.reserve(sc);
        for(uint32_t i=0;i<sc;++i) {
            auto at=header.offset();auto length=header.u32();if(length>max_length)fail("malformed_input","string length",at,"String exceeds maxStringLen");
            if(length>1024*1024)fail("resource_limit","NIF string",at,"String exceeds budget");
            auto bytes=header.bytes(length);std::string text(bytes.begin(),bytes.end());
            if(text.find('\0')!=std::string::npos||!is_valid_utf8(text))fail("unsupported_feature","NIF string encoding",at,"Only NUL-free UTF-8 strings covered");
            string_table.push_back(Json::Object{{"index",i},{"source_offset",at+4},{"length",length},{"raw_hex",hex(bytes)},{"value",text}});strings.push_back(std::move(text));
        }
        auto groups=header.u32();count(header,groups,4,"group count");auto group_table=Json::array();for(uint32_t i=0;i<groups;++i)group_table.push_back(header.u32());
        header.require(total);blocks.reserve(n);
        for(uint32_t i=0;i<n;++i){blocks.push_back({types[indexes[i]],header.offset(),sizes[i]});header.skip(sizes[i]);}
        const auto footer=header.offset();auto rc=header.u32();count(header,rc,4,"footer roots");
        for(uint32_t i=0;i<rc;++i)roots.push_back(ref(header,0,"footer root"));
        if(header.remaining())fail("malformed_input","NIF EOF",header.offset(),"Trailing bytes after footer roots");
        if(roots.empty())fail("malformed_input","footer roots",footer,"No NIF footer roots");
        out.metadata=Json::Object{{"file_version","20.2.0.7"},{"user_version",12},{"bs_version",profile.bs_version},{"footer_source_offset",footer},{"export_raw_hex",std::move(exports)},{"groups",std::move(group_table)}};
        objects.resize(n);out.material_names.resize(n);out.inline_materials.resize(n);out.refraction_shaders.resize(n);out.fire_refraction_shaders.resize(n);
        texture_sets.resize(n);inline_texture_refs.resize(n,no_ref);texture_set_admitted.resize(n,false);
    }
    // One vertex stream, decoded once for both a shape's inline data and a skin
    // partition's vertex buffer. Per-shape degradations are recorded by the caller's
    // type name, so a lane that is not a unit vector falls back to authored axes.
    void decode_colors(std::span<const uint8_t> bytes,uint32_t stride,uint32_t offset,Shape& s) {
        if(!stride||!offset||offset+4>stride||bytes.size()%stride) {
            feature(out.unsupported,"vertex_layout_admitted_partial:color");
            return;
        }
        s.rgba8.reserve(bytes.size()/stride);
        for(size_t start=offset;start<bytes.size();start+=stride)
            s.rgba8.push_back({bytes[start],bytes[start+1],bytes[start+2],bytes[start+3]});
    }
    void decode_vertices(const uint8_t* raw,uint32_t count,const VertexLayout& layout,std::string_view type,
        Shape& s,size_t source_offset,SkinLanes* skin=nullptr) {
        const auto byte_lane=[](uint8_t v){return float(v)*(2.0f/255.0f)-1.0f;};
        if(skin&&layout.skin_lanes) {
            skin->weights.reserve(count);
            skin->bones.reserve(count);
        }
        for(uint32_t i=0;i<count;++i) {
            Reader v(std::span<const uint8_t>(raw+size_t(i)*layout.stride,layout.stride),"vertex");Vertex value;
            if(layout.f32_position){value.position={v.f32(),v.f32(),v.f32()};}else{value.position={v.f16(),v.f16(),v.f16()};}
            if(layout.has_uv){v.seek(layout.uv_offset);value.uv={v.f16(),v.f16()};}
            for(auto x:{value.position.x,value.position.y,value.position.z,value.uv.x,value.uv.y})if(!std::isfinite(x))fail("malformed_input","vertex/UV",source_offset+size_t(i)*layout.stride,"Nonfinite position or UV");
            s.vertices.push_back(value);
            if(skin&&layout.skin_lanes) {
                const auto* lanes=raw+size_t(i)*layout.stride;
                Reader w(std::span<const uint8_t>(lanes+layout.skin_weights_offset,8),"bone weights");
                std::array<float,4> weights{w.f16(),w.f16(),w.f16(),w.f16()};
                for(auto x:weights)if(!std::isfinite(x))fail("malformed_input","bone weights",source_offset+size_t(i)*layout.stride,"Nonfinite skin weight");
                std::array<uint8_t,4> bones{};
                for(unsigned k=0;k<4;++k)bones[k]=lanes[layout.skin_indices_offset+k];
                skin->weights.push_back(weights);
                skin->bones.push_back(bones);
            }
            if(!layout.shading_frames)continue;
            const auto* lane=raw+size_t(i)*layout.stride;
            const auto* nl=lane+layout.normal_offset;const auto* tl=lane+layout.tangent_offset;
            ShadingFrame frame;
            // The bitangent slot sits immediately after the position triplet and
            // before the UV pair, so its type follows the position format.
            Reader bx(std::span<const uint8_t>(lane,layout.stride),"bitangent");
            bx.seek(layout.position_size-(layout.f32_position?4:2));
            const float bitangent_x=layout.f32_position?bx.f32():bx.f16();
            frame.normal={byte_lane(nl[0]),byte_lane(nl[1]),byte_lane(nl[2])};
            frame.tangent={byte_lane(tl[0]),byte_lane(tl[1]),byte_lane(tl[2])};
            const Vec3 bitangent{bitangent_x,byte_lane(nl[3]),byte_lane(tl[3])};
            const auto length_squared=[](Vec3 p){return double(p.x)*p.x+double(p.y)*p.y+double(p.z)*p.z;};
            const auto finite3=[](Vec3 p){return std::isfinite(p.x)&&std::isfinite(p.y)&&std::isfinite(p.z);};
            const auto normal_lane=length_squared(frame.normal),tangent_lane=length_squared(frame.tangent),
                bitangent_lane=length_squared(bitangent);
            // A unit vector quantized to bytes stays within a couple of percent of
            // one; anything else means the lanes are not the vectors the descriptor
            // claims, so the shape is rejected instead of exported with them.
            const auto unit_lane=[](double n){return n>0.81&&n<1.21;};
            // Degrade instead of refusing the shape: a lane that is not a finite unit
            // vector means this vertex descriptor is not the one the reader assumed,
            if(!finite3(frame.normal)||!finite3(frame.tangent)||!finite3(bitangent)||
                !unit_lane(normal_lane)||!unit_lane(tangent_lane)||!unit_lane(bitangent_lane)) {
                // so the frame falls back to the record's authored axes and the
                // deviation is recorded once for the shape.
                frame.normal={0.0f,0.0f,1.0f};frame.tangent={1.0f,0.0f,0.0f};frame.handedness=1.0f;
                if(i==0)feature(out.unsupported,std::string("shading_frame_admitted_as_default:")+std::string(type));
                s.frames.push_back(frame);
                continue;
            }
            // Handedness is the fourth axis the source declares: the sign of the
            // bitangent against the normal-tangent cross product.
            const double nx=double(frame.normal.y)*frame.tangent.z-double(frame.normal.z)*frame.tangent.y;
            const double ny=double(frame.normal.z)*frame.tangent.x-double(frame.normal.x)*frame.tangent.z;
            const double nz=double(frame.normal.x)*frame.tangent.y-double(frame.normal.y)*frame.tangent.x;
            const double projection=nx*bitangent.x+ny*bitangent.y+nz*bitangent.z;
            if(std::abs(projection)<=1e-6) {
                frame.normal={0.0f,0.0f,1.0f};frame.tangent={1.0f,0.0f,0.0f};frame.handedness=1.0f;
                if(i==0)feature(out.unsupported,std::string("shading_frame_admitted_as_default:")+std::string(type));
                s.frames.push_back(frame);
                continue;
            }
            frame.handedness=projection>0?1.0f:-1.0f;
            s.frames.push_back(frame);
        }
    }
    // NiAlphaProperty: flags u16 then threshold u8 (nif.xml; nifly reads the same two
    // fields in NiAlphaProperty::Sync). Bit 9 is the alpha-test enable. Only that bit
    // changes this projection: a blended surface is still drawn opaque with the
    // authored cutout mask, which is what the foliage needs.
    bool alpha_test_property(uint32_t alpha_ref,Json& j,bool& blended,bool* source_over=nullptr,
        uint8_t* threshold_out=nullptr) {
        if(alpha_ref==no_ref||alpha_ref>=blocks.size()||blocks[alpha_ref].type!="NiAlphaProperty")return false;
        Reader ar(std::span(file.bytes).subspan(blocks[alpha_ref].offset,blocks[alpha_ref].size),"NiAlphaProperty");
        // The block starts with NiObjectNET — name ref, extra-data list, controller ref — so
        // flags/threshold sit after it. Reading them at block offset 0 picked up the name
        // index instead, which is why foliage never earned its authored cutout.
        ar.u32();
        const auto extra=ar.u32();
        for(uint32_t i=0;i<extra;++i)ar.u32();
        ar.u32();
        const auto alpha_flags=ar.u16();const auto threshold8=ar.u8();
        const bool tested=(alpha_flags&512)!=0;blended=bool(alpha_flags&1);
        if(threshold_out)*threshold_out=threshold8;
        if(source_over)*source_over=blended&&((alpha_flags>>1)&15)==6&&((alpha_flags>>5)&15)==7;
        j["alpha_property"]=Json::Object{{"block_index",alpha_ref},{"flags",alpha_flags},
            {"alpha_test",tested},{"blend",bool(alpha_flags&1)},{"test_func",(alpha_flags>>10)&7},
            {"threshold_8bit",threshold8},{"evaluated",true}};
        return tested;
    }
    void shape(Reader& r,const Block& b,Object& o,uint32_t index,Json j,bool terrain_land=false,bool object_lod=false,bool diagnostic_model=false,bool skyrim_partial=false) {
        o.shape=true;o.shape_index=out.shapes.size();Shape s;s.block=index;s.name=o.name;s.local=o.local;
        auto bounds=Json::array();auto bounds_offset=b.offset+r.offset();for(unsigned k=0;k<4;++k)bounds.push_back(finite(r));
        auto skin=ref(r,b.offset,"skin"),shader=ref(r,b.offset,"shader"),alpha=ref(r,b.offset,"alpha");s.shader=shader;s.alpha=alpha;
        o.skin_ref=skin;
        if(skin!=no_ref)feature(out.unsupported,"NIF skin dependency on block "+std::to_string(index));
        if(alpha!=no_ref&&!object_lod)feature(out.unsupported,"NIF AlphaProperty dependency on block "+std::to_string(index));
        s.alpha_test=alpha_test_property(alpha,j,s.alpha_blend,&s.alpha_source_over,&s.alpha_test_ref);
        s.alpha_test_ref_authored=s.alpha_test;
        if(shader!=no_ref&&shader<blocks.size()&&blocks[shader].type=="BSEffectShaderProperty")s.effect_shader=true;
        if(!diagnostic_model&&(shader==no_ref||blocks[shader].type!="BSLightingShaderProperty"))feature(out.unsupported,"shader_property_missing_admitted_as_default"); // default opaque material
        auto descriptor_offset=b.offset+r.offset();auto desc=r.u64();auto flags=desc>>44;uint32_t stride=uint32_t(desc&15)*4;
        if(terrain_land) {
            const bool fo4=profile.bs_version==130;
            if(desc!=(fo4?0x0000300000000203ULL:0x0000300000000405ULL))
                fail("unsupported_feature","BTR land descriptor",descriptor_offset,fo4?
                     "Expected BS130 half XYZ, opaque half word and half UV in a 12-byte record":
                     "Expected BS100 f32 XYZ, opaque fourth word and half UV in a 20-byte record");
        }
        if(object_lod&&desc!=0x0001b00000430205ULL&&desc!=0x0003b00005430206ULL)
            fail("unsupported_feature","BTO object descriptor",descriptor_offset,"Expected qualified BS130 half XYZ/UV plus packed normal/tangent lanes, optionally with one authored vertex-colour lane");
        constexpr uint64_t allowed_low=0xfULL|0xf00ULL|0xf0000ULL|0xf00000ULL|0xf000000ULL;
        // 64 is the BSVertexData Skinned bit: four hfloat weights plus four byte bone
        // indices appended after the vertex colour. It is consumed here, so it is no
        // longer part of the "layout admitted partial" degradation.
        constexpr uint64_t allowed_flags=1|2|8|16|32|64|1024;
        // A position is the one attribute every draw needs. FO4 road skirts are authored
        // without a UV channel (vertex position + packed shading frame only, the landscape
        // material texturing them by world position), so a missing UV channel is admitted
        // and recorded rather than refused; the caller derives a planar UV from the model.
        const bool has_uv=(flags&2)!=0;
        if(profile.bs_version==100&&b.type=="BSDynamicTriShape") {
            const auto tris=r.u16(),vertices=r.u16();const auto data_size=r.u32();
            if(skin==no_ref||!vertices||tris||data_size||(flags&1)||!(flags&64)||!has_uv)
                fail("unsupported_feature","dynamic descriptor",descriptor_offset,"Expected BS100 partition-backed dynamic vertices");
            const auto particles=r.u32(),bytes=r.u32();
            if(particles||bytes!=size_t(vertices)*16||r.remaining()!=bytes)
                fail("malformed_input","dynamic vertices",b.offset+r.offset(),"Dynamic XYZ/bitangent count or extent mismatch");
            j["skin_ref"]=skin;j["shader_ref"]=shader;j["alpha_ref"]=alpha;j["block_index"]=index;
            j["geometry_origin"]="BSDynamicTriShape float4 + NiSkinPartition";
            j["dynamic_vertex_offset"]=b.offset+r.offset();j["dynamic_vertex_count"]=vertices;
            dynamic_positions.emplace(index,r.bytes(bytes));
            s.metadata=std::move(j);out.shapes.push_back(std::move(s));pending_skinned_shapes.push_back(out.shapes.size()-1);
            return;
        }
        if(!(flags&1))
            fail("unsupported_feature","vertex descriptor",descriptor_offset,"Descriptor declares no vertex position");
        if((flags&~allowed_flags)||(desc&((uint64_t(1)<<44)-1)&~allowed_low))
            feature(out.unsupported,"vertex_layout_admitted_partial:"+std::to_string(flags));
        const bool full=(flags&1024)!=0;const bool f32_position=full||profile.force_f32;uint32_t position_size=f32_position?16:8;
        auto attr_offset=[desc](unsigned attr){return uint32_t((desc>>(4*attr+2))&0x3c);};
        uint32_t uv_offset=attr_offset(1),end=position_size+4;
        if(has_uv&&uv_offset!=position_size)
            feature(out.unsupported,"vertex_layout_admitted_partial:uv_offset");
        if(!has_uv) {
            if(attr_offset(1))fail("unsupported_feature","absent attribute offset",descriptor_offset,"UV offset declared for an absent UV channel");
            feature(out.unsupported,"vertex_layout_admitted_partial:no_uv");
            end=position_size; // no UV slot between the position triplet and the frame lanes
        }
        auto attrs=Json::object();if(has_uv)attrs["uv"]=uv_offset;
        uint32_t normal_offset=0,tangent_offset=0;
        for(auto [flag,attr,key]:{std::tuple{8u,3u,"normal"},std::tuple{16u,4u,"tangent"},std::tuple{32u,5u,"color"}}) {
            if(flags&flag){auto off=attr_offset(attr);if(off!=end)feature(out.unsupported,std::string("vertex_layout_admitted_partial:")+key);attrs[key]=off;
                if(flag==8u)normal_offset=off;else if(flag==16u)tangent_offset=off;end+=4;}
            else if(attr_offset(attr))fail("unsupported_feature","absent attribute offset",descriptor_offset,"Offset declared for an absent attribute");
        }
        // A descriptor that declares the skin lanes sizes them exactly like every other
        // attribute: weights then indices, 12 bytes. FO4 is the only dialect that
        // authors them; the offsets are only meaningful when the shape really names a
        // BSSkin::Instance, which is checked in the deferred pass.
        const bool skin_lanes=profile.bs_version==130&&(flags&64)!=0;
        uint32_t skin_weights_offset=0,skin_indices_offset=0;
        if(skin_lanes) {
            skin_weights_offset=attr_offset(6);skin_indices_offset=skin_weights_offset+8;
            // Older exporters omit the offset; their stream is tightly packed.
            if(!skin_weights_offset){skin_weights_offset=end;skin_indices_offset=end+8;}
            if(skin_weights_offset<end||skin_indices_offset+4>stride)
                fail("malformed_input","skin lanes",descriptor_offset,"Skin attributes exceed the declared vertex stride");
            end=skin_indices_offset+4;attrs["bone_weights"]=skin_weights_offset;attrs["bone_indices"]=skin_indices_offset;
        }
        if(stride!=end)
            feature(out.unsupported,"vertex_layout_admitted_partial:stride");
        if(flags&32) {
            // Object LOD advertises an authored colour lane in xLODGen output; the
            // LOD projection publishes XYZ/UV only, so the lane is dropped and the
            // shape is recorded instead of the tile being refused.
            if(object_lod)object_lod_ignored_vertex_colors.push_back(index);
            else feature(out.unsupported,"NIF vertex colors on block "+std::to_string(index));
        }
        // BSVertexData shading frames (nif.xml: "Byte fields for normal, tangent
        // and bitangent map [0, 255] to [-1, 1]"). Each 4-byte lane is a 3-byte
        // vector plus the Y/Z component of the bitangent:
        //   normal  = ByteVector3 + Bitangent Y
        //   tangent = ByteVector3 + Bitangent Z
        //   Bitangent X is the 4-byte slot after the position triplet (f32 with a
        //   BS100 f32 position, hfloat with a half position).
        // B is the third axis of the source frame, not a reconstruction from the
        // cross product: |B| is checked to stay near one, which is what makes the
        // three independently stored fields one vector.
        // The strict FO4 object-LOD adapter publishes XYZ/UV/indices, not
        // tangent space. Its exact descriptor still validates the lane layout;
        // don't turn unconsumed bitangent bytes into a draw-admission failure.
        const bool shading_frames=!object_lod&&!skyrim_partial&&(flags&8)&&(flags&16);
        auto count_offset=b.offset+r.offset();uint32_t tris=profile.narrow_triangles?r.u16():r.u32();uint16_t vertices=r.u16();uint32_t size=r.u32();
        // A skinned SSE shape keeps its vertex buffer and triangles in the
        // NiSkinPartition its NiSkinInstance names, and leaves the inline Data Size at
        // zero. The bind pose is the static projection: bones are not evaluated, so the
        // resolution is deferred until the whole block table (including that skin
        // block) has been read.
        if(!tris&&!vertices&&!size&&skin!=no_ref) {
            j["block_index"]=index;j["skin_ref"]=skin;j["shader_ref"]=shader;j["alpha_ref"]=alpha;
            j["descriptor"]=Json::Object{{"raw",desc},{"source_offset",descriptor_offset},{"stride",stride},
                {"position_format",f32_position?"f32x3":"f16x3"}};
            j["geometry_origin"]="NiSkinPartition bind pose";
            s.metadata=std::move(j);out.shapes.push_back(std::move(s));
            pending_skinned_shapes.push_back(out.shapes.size()-1);
            return;
        }
        const auto vertex_bytes=checked_multiply(vertices,stride,"vertices"),index_bytes=checked_multiply(tris,6,"triangles");
        if(!tris||!vertices||vertex_bytes+index_bytes!=size)
            fail("malformed_input","geometry size",b.offset+r.offset()-4,
                "Geometry counts/dataSize disagree: type="+b.type+" block_bytes="+std::to_string(b.size)+
                " triangles="+std::to_string(tris)+" vertices="+std::to_string(vertices)+" stride="+
                std::to_string(stride)+" declared="+std::to_string(size)+" expected="+
                std::to_string(vertex_bytes+index_bytes));
        count(r,tris,6,"triangle count",2000000);r.require(size);
        const auto vertex_offset=b.offset+r.offset();auto raw=r.bytes(vertex_bytes);s.vertices.reserve(vertices);
        VertexLayout layout;layout.stride=stride;layout.position_size=position_size;layout.uv_offset=uv_offset;
        layout.normal_offset=normal_offset;layout.tangent_offset=tangent_offset;layout.f32_position=f32_position;
        layout.shading_frames=shading_frames;layout.has_uv=has_uv;
        layout.skin_lanes=skin_lanes;layout.skin_weights_offset=skin_weights_offset;layout.skin_indices_offset=skin_indices_offset;
        s.uv_absent=!has_uv;
        if(!has_uv)j["uv_channel"]="absent; caller derives a planar UV from the model position";
        const auto this_shape=out.shapes.size();
        SkinLanes* lanes=skin_lanes?&fo4_skin_lanes[this_shape]:nullptr;
        decode_vertices(raw.data(),vertices,layout,b.type,s,vertex_offset,lanes);
        if((flags&32)&&!object_lod&&!terrain_land)decode_colors(raw,stride,attr_offset(5),s);
        if(skin_lanes) {
            j["skin_lanes"]=Json::Object{{"weights_offset",skin_weights_offset},{"indices_offset",skin_indices_offset},
                {"decode","BSVertexData hfloat[4] bone weights + byte[4] bone indices, applied at bind pose by the deferred skin pass"}};
            if(skin!=no_ref)pending_fo4_skinned_shapes.push_back(this_shape);
            else feature(out.unsupported,"skin_lanes_without_skin_instance:block "+std::to_string(index));
        }
        const auto index_offset=b.offset+r.offset();s.indices.reserve(size_t(tris)*3);
        for(size_t i=0;i<size_t(tris)*3;++i){auto v=r.u16();if(!skyrim_partial&&v>=vertices)fail("malformed_input","triangle index",b.offset+r.offset()-2,"Triangle index exceeds vertex count");s.indices.push_back(v);}
        std::ostringstream descriptor_hex;descriptor_hex<<"0x"<<std::hex<<std::setfill('0')<<std::setw(16)<<desc;
        j["block_index"]=index;j["source_bounds"]=std::move(bounds);j["bounds_source_offset"]=bounds_offset;
        j["skin_ref"]=skin;j["shader_ref"]=shader;j["alpha_ref"]=alpha;
        j["descriptor"]=Json::Object{{"raw",desc},{"raw_hex",descriptor_hex.str()},{"source_offset",descriptor_offset},{"flags",flags},{"stride",stride},{"full_precision",full},{"forced_full_precision",profile.force_f32},{"position_format",f32_position?"f32x3":"f16x3"},{"uv_format","f16x2"},{"offsets",std::move(attrs)}};
        j["triangle_count_source_offset"]=count_offset;j["triangle_count_storage"]=profile.narrow_triangles?"u16":"u32";
        if(shading_frames)j["shading_frames"]=Json::Object{{"count",s.frames.size()},
            {"decode","BSVertexData ByteVector3 normal + Bitangent Y, ByteVector3 tangent + Bitangent Z, Bitangent X in the position triplet's fourth slot; byte lanes map [0,255] to [-1,1]"},
            {"handedness","sign of the decoded bitangent against cross(normal, tangent)"},{"normalized",false}};
        j["vertex_data_source_offset"]=vertex_offset;j["index_data_source_offset"]=index_offset;
        j["raw_vertex_sha256"]=sha256(raw);j["raw_vertex_bytes_hex"]=hex(raw);j["index_format"]="u16 widened to u32";
        if(profile.particle_tail) {
            auto at=b.offset+r.offset();auto particle_size=r.u32();j["particle_data_size"]=particle_size;j["particle_data_size_source_offset"]=at;
            if(particle_size) {
                // BS100 serializes half3 positions, half3 normals and u16
                // triangle triples using the main geometry counts. The marker
                // is not the payload byte length (Geometry.cpp:589-612).
                const auto particle_vertices=checked_multiply(vertices,12,"particle positions and normals");
                const auto particle_triangles=checked_multiply(tris,6,"particle triangles");
                if(particle_vertices>std::numeric_limits<size_t>::max()-particle_triangles)
                    fail("resource_limit","particle arrays",at,"Particle payload length overflows");
                r.require(particle_vertices+particle_triangles); // Bound to this block, never the following shader.
                // A second, per-particle stream: the draw keeps this shape's static
                // triangles and does not draw the particle copies.
                r.skip(particle_vertices+particle_triangles);
                feature(out.unsupported,"particle_geometry_not_drawn:block "+std::to_string(index));
            }
        }
        s.metadata=std::move(j);out.shapes.push_back(std::move(s));
    }
    // Resolve a deferred skinned shape from the NiSkinPartition its skin block names.
    // The partition carries the whole vertex buffer plus one entry per submesh; only
    // positions, UVs, frames and triangles are read, so the shape projects at its
    // authored bind pose and the decision is recorded per shape.
    std::map<uint32_t,SkinLanes> classic_skin_lanes;
    void resolve_skinned_shapes(bool posed=false) {
        for(const auto shape_index:pending_skinned_shapes) {
            auto& s=out.shapes[shape_index];
            const auto& o=objects[s.block];
            const auto binding=skin_instances.find(o.skin_ref);
            if(binding==skin_instances.end())
                fail("malformed_input","skinned shape",blocks[s.block].offset,"Skinned shape names no NiSkinInstance block");
            const auto partition_ref=binding->second[1];
            if(partition_ref==no_ref||partition_ref>=blocks.size()||blocks[partition_ref].type!="NiSkinPartition")
                fail("unsupported_feature","skinned partition",blocks[s.block].offset,
                    "A skinned shape requires the NiSkinPartition its skin instance names");
            const auto& pb=blocks[partition_ref];
            Reader r(std::span(file.bytes).subspan(pb.offset,pb.size),"NiSkinPartition");
            const auto partition_count=r.u32();
            const auto data_size=r.u32();
            const auto vertex_size=r.u32();
            const auto desc=r.u64();
            const auto flags=desc>>44;
            const bool f32_position=((flags&1024)!=0)||profile.force_f32;
            auto attr_offset=[desc](unsigned attr){return uint32_t((desc>>(4*attr+2))&0x3c);};
            if(!partition_count||!vertex_size||!data_size||data_size%vertex_size)
                fail("malformed_input","NiSkinPartition",pb.offset,"Partition header is not self-consistent");
            VertexLayout layout;layout.stride=vertex_size;layout.position_size=f32_position?16:8;
            layout.uv_offset=attr_offset(1);layout.f32_position=f32_position;
            layout.shading_frames=(flags&8)&&(flags&16);
            if(flags&8)layout.normal_offset=attr_offset(3);
            if(flags&16)layout.tangent_offset=attr_offset(4);
            if(!layout.shading_frames)
                feature(out.unsupported,"shading_frame_admitted_as_default:NiSkinPartition");
            const auto vertex_count=data_size/vertex_size;
            const auto vertex_offset=size_t(pb.offset)+r.offset();
            auto raw=r.bytes(data_size);
            if(flags&32)decode_colors(raw,vertex_size,attr_offset(5),s);
            s.vertices.reserve(vertex_count);
            // Use each partition's f32 weights with its *own* bone palette and
            // vertex remap. The compact VB repeats this information at f16.
            SkinLanes* lanes=posed&&profile.bs_version==100?&classic_skin_lanes[s.block]:nullptr;
            if(lanes){lanes->weights.resize(vertex_count);lanes->bones.resize(vertex_count);}
            if(const auto positions=dynamic_positions.find(s.block);positions!=dynamic_positions.end()) {
                if(positions->second.size()!=size_t(vertex_count)*16||(flags&1)||!(flags&2)||vertex_size>60||
                    layout.uv_offset+4>vertex_size||(layout.shading_frames&&
                    (layout.normal_offset+4>vertex_size||layout.tangent_offset+4>vertex_size)))
                    fail("malformed_input","dynamic skin partition",pb.offset,"FaceGen streams disagree with the position owner");
                // Present a checked interleaved view to the same vertex decoder.
                layout.stride+=16;layout.position_size=16;layout.f32_position=true;
                layout.uv_offset+=16;layout.normal_offset+=16;layout.tangent_offset+=16;
                std::vector<uint8_t> combined(checked_multiply(vertex_count,layout.stride,"FaceGen vertices"));
                for(size_t i=0;i<vertex_count;++i) {
                    auto* dst=combined.data()+i*layout.stride;
                    std::copy_n(positions->second.data()+i*16,16,dst);
                    std::copy_n(raw.data()+i*vertex_size,vertex_size,dst+16);
                }
                decode_vertices(combined.data(),vertex_count,layout,"BSDynamicTriShape",s,vertex_offset);
            } else decode_vertices(raw.data(),vertex_count,layout,"NiSkinPartition",s,vertex_offset);
            s.indices.clear();
            // Field order mirrored from nifly NiSkinPartition::Sync (src/Skin.cpp) for
            // user version 12 / stream 100, which is what both Skyrim lines use. The
            // whole vertex buffer lives in this block and nifly sets bMappedIndices to
            // false for this version pair, so a partition's triangles index that buffer
            // directly: they are global vertex indices, not partition-local ones. Per
            // partition, in file order:
            //   u16 numVertices, numTriangles, numBones, numStrips, numWeightsPerVertex
            //   u16 bones[numBones]
            //   u8 hasVertexMap      -> u16 vertexMap[numVertices]
            //   u8 hasVertexWeights  -> VertexWeight[numVertices]   (4 f32 = 16 bytes)
            //   u16 stripLengths[numStrips]
            //   u8 hasFaces          -> u16 strips[numStrips][length]
            //   Triangle triangles[numTriangles] when numStrips == 0 and hasFaces
            //   u8 hasBoneIndices    -> BoneIndices[numVertices]    (4 u8 = 4 bytes)
            //   u8 lodLevel, u8 globalVB
            //   u64 vertexDesc
            //   Triangle trueTriangles[numTriangles]
            // sizeof(VertexWeight) and sizeof(BoneIndices) are fixed by their structs,
            // never by numWeightsPerVertex; using the count there is what shifted every
            // partition after the first one in the earlier attempt.
            for(uint32_t p=0;p<partition_count;++p) {
                const auto vertices=r.u16(),triangles=r.u16(),bones=r.u16(),strips=r.u16(),weights=r.u16();
                const auto palette=r.bytes(size_t(bones)*2);
                const auto has_map=r.u8();
                const auto remap=r.bytes(has_map?size_t(vertices)*2:0);
                const auto has_weights=r.u8();
                const auto influences=r.bytes(has_weights?size_t(vertices)*16:0);
                std::vector<uint16_t> strip_lengths;
                strip_lengths.reserve(strips);
                for(uint16_t k=0;k<strips;++k)strip_lengths.push_back(r.u16());
                const auto has_faces=r.u8();
                std::vector<uint16_t> strip_indices;
                if(strips) {
                    for(const auto length:strip_lengths) {
                        std::vector<uint16_t> strip;
                        strip.reserve(length);
                        for(uint16_t k=0;k<length;++k)strip.push_back(r.u16());
                        // nifly GenerateTrianglesFromStrips alternates the winding per
                        // step; the draw is two-sided so only the vertex set matters.
                        for(size_t k=2;k<strip.size();++k) {
                            if(k%2==0) {
                                strip_indices.push_back(strip[k-2]);
                                strip_indices.push_back(strip[k-1]);
                                strip_indices.push_back(strip[k]);
                            } else {
                                strip_indices.push_back(strip[k-1]);
                                strip_indices.push_back(strip[k-2]);
                                strip_indices.push_back(strip[k]);
                            }
                        }
                    }
                    if(strip_indices.size()!=size_t(triangles)*3)
                        feature(out.unsupported,"skinned_strip_triangle_count:block "+std::to_string(s.block)+
                            ":partition "+std::to_string(p));
                } else if(has_faces) {
                    strip_indices.reserve(size_t(triangles)*3);
                    for(size_t k=0;k<size_t(triangles)*3;++k)strip_indices.push_back(r.u16());
                }
                const auto has_bone_indices=r.u8();
                const auto bone_map=r.bytes(has_bone_indices?size_t(vertices)*4:0);
                if(lanes&&has_weights&&has_bone_indices&&weights<=4) {
                    Reader vertex_ids(remap,"skin vertex IDs"),values(influences,"skin weights"),ids(palette,"skin palette");
                    for(size_t j=0;j<vertices;++j) {
                        const size_t v=has_map?vertex_ids.u16():j;
                        std::array<float,4> w{};std::array<uint8_t,4> b{};
                        bool valid=v<vertex_count;
                        for(size_t k=0;k<4;++k) {
                            w[k]=values.f32();
                            if(w[k]==0)continue;
                            const auto index=bone_map[4*j+k];
                            if(index>=bones||!std::isfinite(w[k])||w[k]<0||w[k]>1.001f){valid=false;continue;}
                            ids.seek(2*index);const auto slot=ids.u16();
                            if(slot>=skin_bones[o.skin_ref].size()||slot>255){valid=false;continue;}
                            b[k]=static_cast<uint8_t>(slot);
                        }
                        if(valid){lanes->weights[v]=w;lanes->bones[v]=b;}
                    }
                }
                r.u8();              // per-partition LOD level
                r.u8();              // global vertex buffer flag
                r.u64();             // the partition's own vertex descriptor
                std::vector<uint16_t> true_indices;
                true_indices.reserve(size_t(triangles)*3);
                for(size_t k=0;k<size_t(triangles)*3;++k)true_indices.push_back(r.u16());
                const auto& chosen=true_indices.empty()?strip_indices:true_indices;
                for(const auto index:chosen) {
                    if(index>=s.vertices.size())
                        fail("malformed_input","skinned triangle index",pb.offset,
                            "Partition triangle index "+std::to_string(index)+
                            " exceeds the partition vertex buffer of "+std::to_string(s.vertices.size())+
                            " (partition "+std::to_string(p)+" of "+std::to_string(partition_count)+")");
                    s.indices.push_back(index);
                }
            }
            feature(out.unsupported,"skinned_geometry_admitted_bind_pose:block "+std::to_string(s.block));
            if(profile.bs_version==100)feature(out.unsupported,"skinned_bind_pose_approx:block "+std::to_string(s.block));
        }
    }
    // Model-space transform of every block reachable from a footer root, composed the
    // same way graph() composes it (parent * local). Only nodes contribute a transform;
    // a non-AV child inherits its parent's.
    std::map<uint32_t,Mat4> model_space_nodes() {
        std::map<uint32_t,Mat4> world;
        std::function<void(uint32_t,const Mat4&,size_t)> visit=[&](uint32_t i,const Mat4& parent,size_t depth) {
            if(i==no_ref||i>=objects.size()||depth>512)return;
            if(world.contains(i))return;
            const auto& o=objects[i];
            const Mat4 here=o.av?multiply(parent,o.local):parent;
            world.emplace(i,here);
            for(auto child:o.children)visit(child,here,depth+1);
        };
        for(auto root:roots)visit(root,identity_matrix(),0);
        return world;
    }
    // FaceGen's flat bone nodes are translation-only placeholders. Their rotations
    // must come from the race skeleton, not from the FaceGeom file. Its BoneData
    // maps shape -> bone; the result is converted back to the shape's local space
    // because graph() will apply the shape's world transform exactly once.
    void resolve_fo4_skinned_shapes(const FileData* skeleton,const Fo4IdlePose* idle) {
        const auto world=model_space_nodes();
        std::map<std::string,Mat4> rig;
        const bool face=file.source.logical_path.starts_with("meshes/actors/character/facegendata/facegeom/");
        if(idle&&!skeleton)feature(out.unconsumed,"actor_idle_pose_partial:missing_rig");
        if(skeleton) {
            try {
                Parser p(*skeleton,NifDialect::Fo4Bs130);
                p.read_table();p.read_blocks();p.graph();
                // Animation tracks name driver nodes (Spine1, Head), while
                // BSSkin also weights helper children (SPINE1, Head_skin).
                // Inherit the nearest driven ancestor's world-space delta;
                // never multiply already accumulated animation deltas again.
                const auto rest=p.model_space_nodes();
                std::set<uint32_t> visited;
                std::function<void(uint32_t,const Mat4*,size_t)> visit=[&](uint32_t block,const Mat4* delta,size_t depth){
                    if(depth>512||!rest.contains(block)||!visited.insert(block).second)return;
                    const auto& bone=p.objects[block];
                    if(bone.node&&!bone.name.empty()) {
                        if(idle) {
                            auto key=bone.name;
                            for(auto& c:key)if(c>='A'&&c<='Z')c=char(c-'A'+'a');
                            const auto found=idle->find(key);
                            if(found!=idle->end())delta=&found->second;
                        }
                        const auto& matrix=rest.at(block);
                        rig.emplace(bone.name,delta?multiply(*delta,matrix):matrix);
                    }
                    for(auto child:bone.children)visit(child,delta,depth+1);
                };
                for(auto root:p.roots)visit(root,nullptr,0);
            } catch(const Error& e) {
                if(idle)feature(out.unconsumed,"actor_idle_pose_partial:invalid_rig");
                feature(out.unconsumed,"facegen_skeleton_unavailable:"+e.code());
            }
        }
        for(const auto shape_index:pending_fo4_skinned_shapes) {
            auto& s=out.shapes[shape_index];
            const auto& o=objects[s.block];
            const auto bones=fo4_skin_bones.find(o.skin_ref);
            const auto data=fo4_skin_data.find(o.skin_ref);
            const auto lanes=fo4_skin_lanes.find(shape_index);
            if(bones==fo4_skin_bones.end()||data==fo4_skin_data.end()||lanes==fo4_skin_lanes.end()||bones->second.empty()) {
                feature(out.unsupported,"skin_lanes_without_skin_instance:block "+std::to_string(s.block));
                continue;
            }
            const auto rows=fo4_bone_data.find(data->second);
            if(rows==fo4_bone_data.end()||rows->second.size()!=bones->second.size()) {
                feature(out.unsupported,"skin_bone_order_mismatch:block "+std::to_string(s.block));
                continue;
            }
            Mat4 to_local;
            const auto shape_world=world.find(s.block);
            if(shape_world==world.end()||!invert_affine(shape_world->second,to_local)) {
                feature(out.unsupported,"skin_shape_world_not_invertible:block "+std::to_string(s.block));
                continue;
            }
            std::vector<Mat4> bind;bind.reserve(bones->second.size());bool reachable=true;
            std::optional<Mat4> head;
            std::vector<size_t> unmatched;
            for(size_t k=0;k<bones->second.size();++k) {
                const auto id=bones->second[k];
                const auto bone_world=world.find(id);
                if(bone_world==world.end()) { reachable=false;break; }
                const auto& name=objects[id].name;
                const auto match=rig.find(name);
                const auto& node=match==rig.end()?bone_world->second:match->second;
                bind.push_back(multiply(multiply(to_local,node),rows->second[k]));
                if(match==rig.end())unmatched.push_back(k);
                else if(name=="HEAD"||name=="Head_skin")head=bind.back();
            }
            // Hair cloth bones have no static equivalent on the race skeleton.
            // Attach those weights to the same shape's resolved head bind instead
            // of mixing in FaceGen's identity rotations or a guessed world offset.
            if(idle&&!unmatched.empty())feature(out.unconsumed,"actor_idle_pose_partial:unmapped_bone:block "+std::to_string(s.block));
            if(head&&!unmatched.empty()&&(face||!idle)) {
                for(auto k:unmatched)bind[k]=*head;
                feature(out.unconsumed,"facegen_unmatched_bones_follow_head:block "+std::to_string(s.block));
            }
            if(!reachable) {
                feature(out.unsupported,"skin_bone_unreachable:block "+std::to_string(s.block));
                continue;
            }
            auto& weights=lanes->second.weights;const auto& indices=lanes->second.bones;
            if(weights.size()!=s.vertices.size()||indices.size()!=s.vertices.size()) {
                feature(out.unsupported,"skin_lane_count_mismatch:block "+std::to_string(s.block));
                continue;
            }
            // At rest, corresponding shape-to-model matrices should agree to
            // rounding error. Large spread can reveal a missing skeletal basis.
            float spread=0;
            for(const auto& m:bind)for(int i=0;i<12;++i)spread=std::max(spread,std::abs(m.m[i]-bind.front().m[i]));
            const auto [blended,unanimated]=blend_skin(s,bind,lanes->second);
            if(unanimated)feature(out.unsupported,"skin_vertex_without_bone:block "+std::to_string(s.block));
            s.metadata["skin"]=Json::Object{{"instance_block",o.skin_ref},{"bone_data_block",data->second},
                {"skeleton_matches",bind.size()-unmatched.size()},
                {"bone_count",bind.size()},{"blended_vertices",blended},
                {"bind_policy","BSSkin::BoneData transform composed with the bone node's model-space bind, blended by the authored per-vertex weights, then expressed in the shape's local space"},
                {"bind_spread",spread},{"bind_matrix_row_major",matrix_json(bind.front())}};
        }
    }
    static std::pair<size_t,size_t> blend_skin(Shape& s,const std::vector<Mat4>& bind,const SkinLanes& lanes) {
            const auto& weights=lanes.weights;const auto& indices=lanes.bones;
            size_t blended=0,unanimated=0;
            for(size_t v=0;v<s.vertices.size();++v) {
                const auto& w=weights[v];const auto& b4=indices[v];
                double px=0,py=0,pz=0,applied=0;
                double nx=0,ny=0,nz=0,tx=0,ty=0,tz=0;
                for(unsigned k=0;k<4;++k) {
                    if(!(w[k]>0))continue;
                    if(b4[k]>=bind.size()){++unanimated;continue;}
                    const auto& m=bind[b4[k]].m;
                    const auto& p=s.vertices[v].position;
                    px+=w[k]*(double(m[0])*p.x+double(m[1])*p.y+double(m[2])*p.z+m[3]);
                    py+=w[k]*(double(m[4])*p.x+double(m[5])*p.y+double(m[6])*p.z+m[7]);
                    pz+=w[k]*(double(m[8])*p.x+double(m[9])*p.y+double(m[10])*p.z+m[11]);
                    applied+=w[k];
                    if(v<s.frames.size()) {
                        const auto& f=s.frames[v];
                        nx+=w[k]*(double(m[0])*f.normal.x+double(m[1])*f.normal.y+double(m[2])*f.normal.z);
                        ny+=w[k]*(double(m[4])*f.normal.x+double(m[5])*f.normal.y+double(m[6])*f.normal.z);
                        nz+=w[k]*(double(m[8])*f.normal.x+double(m[9])*f.normal.y+double(m[10])*f.normal.z);
                        tx+=w[k]*(double(m[0])*f.tangent.x+double(m[1])*f.tangent.y+double(m[2])*f.tangent.z);
                        ty+=w[k]*(double(m[4])*f.tangent.x+double(m[5])*f.tangent.y+double(m[6])*f.tangent.z);
                        tz+=w[k]*(double(m[8])*f.tangent.x+double(m[9])*f.tangent.y+double(m[10])*f.tangent.z);
                    }
                }
                if(applied<=1e-6) { ++unanimated;continue; }
                s.vertices[v].position={float(px/applied),float(py/applied),float(pz/applied)};
                if(v<s.frames.size()) {
                    // The bind transform is rigid, so normalising the blended frame keeps
                    // it a frame; a degenerate blend keeps the authored one.
                    const auto length=[](double x,double y,double z){return std::sqrt(x*x+y*y+z*z);};
                    const double nl=length(nx,ny,nz),tl=length(tx,ty,tz);
                    if(nl>1e-6&&tl>1e-6) {
                        s.frames[v].normal={float(nx/nl),float(ny/nl),float(nz/nl)};
                        s.frames[v].tangent={float(tx/tl),float(ty/tl),float(tz/tl)};
                    }
                }
                ++blended;
            }
            return {blended,unanimated};
    }
    void pose_skyrim(const Fo4IdlePose& pose) {
        // BS100 vertices here are already in the accepted rest pose. graph()
        // has resolved the special FaceGen head-space attachment, so conjugate
        // each world delta by the actual shape transform before blending.
        for(const auto& inst:out.instances) {
            auto& s=out.shapes[inst.shape];
            const auto found=classic_skin_lanes.find(s.block);
            if(found==classic_skin_lanes.end())continue;
            const auto skin=objects[s.block].skin_ref;
            Mat4 local;
            if(!invert_affine(inst.world,local)) {
                feature(out.unconsumed,"actor_idle_pose_partial:singular_shape");continue;
            }
            std::vector<Mat4> deltas;
            bool partial=false;
            for(auto id:skin_bones[skin]) {
                std::string name=id<objects.size()?objects[id].name:"";
                for(auto& c:name)if(c>='A'&&c<='Z')c=char(c-'A'+'a');
                const auto match=pose.find(name);
                if(match==pose.end()) {deltas.push_back(identity_matrix());partial=true;}
                else deltas.push_back(multiply(multiply(local,match->second),inst.world));
            }
            const auto [count,unmapped]=blend_skin(s,deltas,found->second);
            if(partial||unmapped)feature(out.unconsumed,"actor_idle_pose_partial:partition:block "+std::to_string(s.block));
            s.metadata["idle_blended_vertices"]=count;
        }
    }
    // A classic shape (BSVER 83) keeps only its identity here: the geometry lives in
    // the NiTriShapeData block it names, which may follow it in file order, so the
    // decode is deferred until the whole block table is read.
    void classic_shape(Reader& r,const Block& b,Object& o,uint32_t index,Json j) {
        o.shape=true;o.shape_index=out.shapes.size();Shape s;s.block=index;s.name=o.name;s.local=o.local;
        // This dialect carries no bounding sphere on the shape: the sphere lives in the
        // geometry data block, so the references follow the AV object directly.
        auto bounds=Json::array();const auto bounds_offset=b.offset+r.offset();
        const auto data=ref(r,b.offset,"geometry data"),skin=ref(r,b.offset,"skin");
        o.skin_ref=skin;
        if(skin!=no_ref)feature(out.unsupported,"NIF skin dependency on block "+std::to_string(index));
        // Two legacy property words and a flag byte sit between the skin reference and
        // the shader reference in this dialect; they carry no draw state this reader
        // uses.
        r.skip(8);r.u8();
        auto shader=ref(r,b.offset,"shader"),alpha=ref(r,b.offset,"alpha");
        if(shader!=no_ref&&shader<blocks.size()&&blocks[shader].type=="BSEffectShaderProperty")
            s.effect_shader=true;
        if(shader==no_ref||shader>=blocks.size()||blocks[shader].type!="BSLightingShaderProperty") {
            feature(out.unsupported,"shader_property_missing_admitted_as_default");
            shader=no_ref;
        }
        if(alpha!=no_ref)feature(out.unsupported,"NIF AlphaProperty dependency on block "+std::to_string(index));
        s.alpha_test=alpha_test_property(alpha,j,s.alpha_blend,&s.alpha_source_over,&s.alpha_test_ref);
        s.alpha_test_ref_authored=s.alpha_test;
        // A LOD shape appends its three level sizes, which a static draw does not use.
        if(b.type=="BSLODTriShape")r.skip(12);
        if(r.remaining())fail("malformed_input","classic shape extent",b.offset+r.offset(),"Unexpected NiTriShape tail");
        s.shader=shader;s.alpha=alpha;
        j["block_index"]=index;j["source_bounds"]=std::move(bounds);j["bounds_source_offset"]=bounds_offset;
        j["geometry_data_ref"]=data;j["skin_ref"]=skin;j["shader_ref"]=shader;j["alpha_ref"]=alpha;
        j["geometry_origin"]="separate geometry data block";
        s.metadata=std::move(j);out.shapes.push_back(std::move(s));
        const auto shape_index=out.shapes.size()-1;
        classic_data_ref[shape_index]=data;
        pending_classic_shapes.push_back(static_cast<uint32_t>(shape_index));
    }
    // NiGeometryData as nif.xml defines it for 20.2.0.7 / BSVER 83, then the
    // NiTriShapeData triangle section. Every array length comes from the stream, so the
    // block must be consumed exactly or the shape is refused rather than guessed.
    void resolve_classic_shapes() {
        for(const auto shape_index:pending_classic_shapes) {
            auto& s=out.shapes[shape_index];
            const auto data_ref=classic_data_ref.at(shape_index);
            if(data_ref==no_ref||data_ref>=blocks.size()||
                (blocks[data_ref].type!="NiTriShapeData"&&blocks[data_ref].type!="NiTriStripsData"))
                fail("malformed_input","NiTriShape data",blocks[s.block].offset,"Classic shape names no geometry data block");
            const bool stripped=blocks[data_ref].type=="NiTriStripsData";
            const auto& db=blocks[data_ref];
            Reader r(std::span(file.bytes).subspan(db.offset,db.size),db.type);
            r.u32();                                       // group id, always zero
            const auto vertices=r.u16();
            r.u8();r.u8();                                 // keep flags, compress flags
            const auto has_vertices=r.u8();
            if(!has_vertices||!vertices)
                fail("malformed_input","NiGeometryData",db.offset,"Classic geometry declares no vertices");
            const auto vertex_offset=size_t(db.offset)+r.offset();
            auto positions=r.bytes(size_t(vertices)*12);
            const auto flags=r.u16();
            r.u32();                                       // material CRC
            const auto has_normals=r.u8();
            std::vector<Vec3> normals;
            if(has_normals) {
                auto raw=r.bytes(size_t(vertices)*12);
                normals.reserve(vertices);
                for(uint16_t i=0;i<vertices;++i) {
                    Reader v(raw.subspan(size_t(i)*12,12),"normal");
                    const Vec3 n{v.f32(),v.f32(),v.f32()};
                    if(!std::isfinite(n.x)||!std::isfinite(n.y)||!std::isfinite(n.z))
                        fail("malformed_input","normals",vertex_offset,"Nonfinite classic normal");
                    normals.push_back(n);
                }
            }
            std::vector<Vec3> tangents,bitangents;
            if(has_normals&&(flags&0x1000)) {
                auto raw_t=r.bytes(size_t(vertices)*12);auto raw_b=r.bytes(size_t(vertices)*12);
                tangents.reserve(vertices);bitangents.reserve(vertices);
                for(uint16_t i=0;i<vertices;++i) {
                    Reader tv(raw_t.subspan(size_t(i)*12,12),"tangent"),bv(raw_b.subspan(size_t(i)*12,12),"bitangent");
                    tangents.push_back(Vec3{tv.f32(),tv.f32(),tv.f32()});
                    bitangents.push_back(Vec3{bv.f32(),bv.f32(),bv.f32()});
                }
            }
            r.skip(16);                                     // centre and radius
            const auto has_colors=r.u8();
            if(has_colors) {r.skip(size_t(vertices)*16);feature(out.unsupported,"NIF vertex colors on block "+std::to_string(s.block));}
            const uint32_t uv_sets=flags&1u;
            std::vector<Vec2> uvs(vertices);
            if(uv_sets) {
                auto raw=r.bytes(size_t(vertices)*8u*uv_sets);
                for(uint16_t i=0;i<vertices;++i) {
                    Reader v(raw.subspan(size_t(i)*8,8),"uv");
                    uvs[i]={v.f32(),v.f32()};
                }
            } else {
                feature(out.unsupported,"classic uv missing admitted as zero");
            }
            r.skip(2);                                      // consistency flags
            const auto additional=r.u32();
            if(additional!=no_ref)feature(out.unconsumed,"opaque additional geometry data at block "+std::to_string(additional));
            const auto triangles=r.u16();
            const auto triangle_points=r.u32();
            const auto has_triangles=r.u8();
            if(!triangles||!has_triangles||triangle_points!=size_t(triangles)*3)
                fail("malformed_input","NiTriShapeData",db.offset,"Classic geometry triangle header is not self-consistent");
            if(stripped)
                fail("unsupported_feature","NiTriStripsData",db.offset,"Strip geometry is not covered yet");
            const auto index_offset=size_t(db.offset)+r.offset();
            auto indices=r.bytes(size_t(triangles)*6);
            s.indices.reserve(size_t(triangles)*3);
            for(size_t i=0;i<size_t(triangles)*3;++i) {
                const auto v=uint32_t(indices[i*2])|(uint32_t(indices[i*2+1])<<8);
                if(v>=vertices)fail("malformed_input","triangle index",index_offset+i*2,"Classic triangle index exceeds vertex count");
                s.indices.push_back(v);
            }
            const auto match_groups=r.u16();
            if(match_groups)fail("unsupported_feature","NiTriShapeData match groups",db.offset,"Match groups are not covered");
            if(r.remaining())fail("malformed_input","NiGeometryData extent",size_t(db.offset)+r.offset(),"Trailing bytes in the geometry data block");
            s.vertices.reserve(vertices);
            for(uint16_t i=0;i<vertices;++i) {
                Reader v(positions.subspan(size_t(i)*12,12),"vertex");
                Vertex value;
                value.position={v.f32(),v.f32(),v.f32()};
                value.uv=uv_sets?uvs[i]:Vec2{};
                if(!std::isfinite(value.position.x)||!std::isfinite(value.position.y)||!std::isfinite(value.position.z))
                    fail("malformed_input","vertex",vertex_offset+size_t(i)*12,"Nonfinite classic position");
                s.vertices.push_back(value);
            }
            s.frames.reserve(vertices);
            bool defaulted=false;
            for(uint16_t i=0;i<vertices;++i) {
                if(!tangents.empty()) {
                    const auto n=normals[i],t=tangents[i],b=bitangents[i];
                    const double nx=double(n.y)*t.z-double(n.z)*t.y;
                    const double ny=double(n.z)*t.x-double(n.x)*t.z;
                    const double nz=double(n.x)*t.y-double(n.y)*t.x;
                    const double projection=nx*b.x+ny*b.y+nz*b.z;
                    if(std::isfinite(projection)&&std::abs(projection)>1e-6) {
                        s.frames.push_back({n,t,projection>0?1.0f:-1.0f});
                        continue;
                    }
                }
                // Unlike a missing frame array, a zero-filled individual frame
                // bypasses geometry derivation and invalidates the whole export.
                // Match the packed BSTriShape fallback only on affected vertices.
                s.frames.push_back({{0,0,1},{1,0,0},1});
                defaulted=true;
            }
            if(defaulted)feature(out.unsupported,"shading_frame_admitted_as_default:NiTriShapeData");
            s.metadata["vertex_count"]=vertices;s.metadata["triangle_count"]=triangles;
            s.metadata["bs_data_flags"]=flags;s.metadata["uv_sets"]=uv_sets;
            s.metadata["tangents"]= !tangents.empty();
        }
    }
    static bool inert_particle_block(std::string_view type) {
        // The particle subsystem is one machine: emitters, modifiers, their controllers
        // and the bool/data blocks those controllers drive. A still draw evaluates none
        // of it, so the blocks are evidence rather than a refusal.
        return type.starts_with("NiPSys")||type.starts_with("BSPSys")||type=="NiBoolData"||
            type=="NiBoolInterpolator"||type=="NiBoolTimelineInterpolator";
    }
    void shader(Reader& r,const Block& b,Object& o,uint32_t index) {        // BS130 carries shader type BEFORE NiObjectNET Name. A nonempty Name
        // does not cause the BS>139 external-material early return here.
        auto type=r.u32();auto j=net(r,b.offset,o,index);auto fields=Json::array();
        auto number=[&](std::string key){auto at=b.offset+r.offset();auto bits=r.u32();float v=std::bit_cast<float>(bits);if(!std::isfinite(v))fail("malformed_input",key,at,"Nonfinite shader float");fields.push_back(Json::Object{{"name",key},{"source_offset",at},{"raw_bits",bits},{"value",v}});return v;};
        auto f1=r.u32(),f2=r.u32();
        out.lighting_vertex_flags[index]={bool(f2&32),bool(f1&8)};
        for(auto key:{"uv_offset_u","uv_offset_v","uv_scale_u","uv_scale_v"})number(key);
        auto textures=ref(r,b.offset,"texture set");
        for(auto key:{"emissive_r","emissive_g","emissive_b","emissive_multiple"})number(key);
        auto root_material=name(r,b.offset);auto clamp=r.u32();auto alpha=number("alpha");
        for(auto key:{"refraction_strength","glossiness","specular_r","specular_g","specular_b","specular_strength","subsurface_rolloff"})number(key);
        auto rim=number("rimlight_power2");if(rim==std::numeric_limits<float>::max())number("backlight_power");
        for(auto key:{"grayscale_to_palette_scale","fresnel_power","wetness_spec_scale","wetness_spec_power","wetness_minvar","wetness_envmap_scale","wetness_fresnel","wetness_metalness"})number(key);
        if(type==1){number("environment_map_scale");auto ssr=r.u8(),wet=r.u8();if(ssr>1||wet>1)fail("malformed_input","shader SSR bool",b.offset+r.offset()-2,"Invalid shader Boolean");j["use_ssr"]=ssr;j["wetness_use_ssr"]=wet;}
        else if(type!=0){feature(out.unsupported,"NIF lighting subtype "+std::to_string(type));j["opaque_subtype_tail_hex"]=hex(r.bytes(r.remaining()));}
        if(f1&(2|8)||f2&32||alpha!=1)feature(out.unsupported,"NIF skin/vertex alpha/colors/nonopaque shader on block "+std::to_string(index));
        const bool texture_set_material=o.name.empty();
        if(texture_set_material) {
            // FO4 LOD terrain tiles bind a texture set instead of a local BGSM. Degrade the
            // material to slot0 diffuse + slot1 normal and keep the tile drawable.
            out.inline_materials[index]=LocalMaterial{};
            out.inline_materials[index]->alpha=alpha;
            inline_texture_refs[index]=textures;
            texture_set_admitted[index]=true;
            j["material_mode"]="texture_set_material_admitted_as_default";
            feature(out.unconsumed,"texture_set_material_admitted_as_default");
        } else {
            out.material_names[index]=normalize_authored_material_path(o.name);
            if(!out.material_names[index].ends_with(".bgsm"))fail("unsupported_format","shader material",b.offset+4,"Shader material must be BGSM");
            feature(out.unconsumed,"NIF shader lighting state at block "+std::to_string(index)+"; local BGSM projection is authoritative");
        }
        j["block_index"]=index;j["shader_type_before_name"]=type;j["early_return"]=false;j["shader_flags1"]=f1;j["shader_flags2"]=f2;
        j["texture_set_ref"]=textures;j["root_material_name"]=root_material;j["texture_clamp"]=clamp;j["fields"]=std::move(fields);
        j["material_logical"]=out.material_names[index];j["texture_set_ref"]=textures;shader_table.push_back(std::move(j));
    }
    void classic_shader(Reader& r,const Block& b,Object& o,uint32_t index) {
        // BS100 default lighting wire facts: nifly Objects.cpp:12-24,
        // Shaders.cpp:207-228,450-498. This is an independent bounded reader.
        Json fields=Json::array();
        auto integer=[&](const char* key) {
            auto at=b.offset+r.offset();auto value=r.u32();
            fields.push_back(Json::Object{{"name",key},{"source_offset",at},{"width",4},{"type","u32"},{"value",value}});return value;
        };
        auto floats=[&](const char* key,unsigned n) {
            auto at=b.offset+r.offset();std::vector<float> values;Json vals=Json::array(),bits=Json::array();
            for(unsigned k=0;k<n;++k){float v=finite(r);values.push_back(v);vals.push_back(v);bits.push_back(std::bit_cast<uint32_t>(v));}
            fields.push_back(Json::Object{{"name",key},{"source_offset",at},{"width",n*4},{"type",n==1?"f32":"f32-array"},
                {"value",n==1?Json(values[0]):std::move(vals)},{"raw_bits",n==1?Json(std::bit_cast<uint32_t>(values[0])):std::move(bits)}});return values;
        };
        auto type=integer("shaderType");auto j=net(r,b.offset,o,index,&fields);
        // Any BS100 lighting subtype is projected as the default single layer: slot 0
    // diffuse, slot 1 normal. Extra channels (glow/parallax/envmap/multi-layer)
    // are not consumed and the subtype is recorded so the evidence names what
    // was degraded.
    if(type!=0)feature(out.unsupported,"lighting_subtype_admitted_as_default:"+std::to_string(type));
        LocalMaterial m;m.source=file.source;
        const auto f1=integer("shaderFlags1"),f2=integer("shaderFlags2");
        out.lighting_vertex_flags[index]={bool(f2&32),bool(f1&8)};
        constexpr uint32_t decal_flags=(1u<<26)|(1u<<27);
        m.tes5_transmissive_candidate=type==1&&!(f1&decal_flags);
        m.tes5_dynamic_decal=(f1&decal_flags)==decal_flags;
        const auto uv_offset=floats("uvOffset",2),uv_scale=floats("uvScale",2);
        m.uv_offset={uv_offset[0],uv_offset[1]};m.uv_scale={uv_scale[0],uv_scale[1]};
        auto texture_offset=b.offset+r.offset();auto texture_set=ref(r,b.offset,"classic texture set");
        fields.push_back(Json::Object{{"name","textureSetRef"},{"source_offset",texture_offset},{"width",4},{"type","u32"},{"value",texture_set}});
        const auto ec=floats("emissiveColor",3);const auto mult=floats("emissiveMultiple",1)[0];
        // SLSF2_Glow_Map selects the authored slot; SLSF1_Own_Emit admits
        // the explicitly serialized shader color even without a glow page.
        const bool glow=(f2&(1u<<6))!=0,own=(f1&(1u<<22))!=0;
        if(glow||own) {
            LocalEmission e{{ec[0],ec[1],ec[2]},mult,{}};
            if(glow&&!own&&e.color.x==0&&e.color.y==0&&e.color.z==0)e.color={1,1,1};
            if(valid_emission(e)) {
                m.emissive=std::move(e);
                if(glow)classic_glow_shaders.insert(index);
                if(own)classic_own_emit_shaders.insert(index);
            }
            else feature(out.unconsumed,"emissive_values_unqualified:block "+std::to_string(index));
        }
        const auto clamp=integer("textureClampMode");
        if(clamp>3)fail("unsupported_feature","textureClampMode",b.offset+r.offset()-4,"Unknown classic texture clamp mode");
        // Classic shader clamp enum: S wrap is bit 1, T wrap is bit 0.
        // Derived from the shader enum, not from the external BGSM format.
        m.wrap_u=(clamp&2)!=0;m.wrap_v=(clamp&1)!=0;
        m.alpha=floats("alpha",1)[0];const float refraction=floats("refractionStrength",1)[0];
        const auto specular_at=b.offset+r.offset();
        const auto glossiness=floats("glossiness",1)[0];
        // TES5 BSLightingShaderProperty flags1: Refraction / Fire_Refraction.
        // The authored nonzero strength also identifies a refraction layer.
        constexpr uint32_t refraction_mask=(1u<<15)|(1u<<16);
        out.refraction_shaders[index]=(f1&refraction_mask)!=0||refraction!=0.f;
        out.fire_refraction_shaders[index]=(f1&(1u<<16))!=0;
        const auto specular_color=floats("specularColor",3);
        const auto specular_strength=floats("specularStrength",1)[0];
        m.tes5_specular=Tes5Specular{index,specular_at,glossiness,
            {specular_color[0],specular_color[1],specular_color[2]},specular_strength};
        floats("softlighting",1);floats("rimlightPower",1);
        // Fixed Skyrim flags (Shaders.hpp:49-117). Lighting-only values remain
        // raw/unconsumed; only source-defined draw state is projected here.
        m.two_sided=(f2&(1u<<4))!=0;m.z_test=(f1&(1u<<31))!=0;m.z_write=(f2&1)!=0;
        if(f1&(2|8|16|32)||f2&32)feature(out.unsupported,"classic skin/vertex alpha/colors/palette shader on block "+std::to_string(index));
        if(f2&((1u<<29)|(1u<<19))||f1&((1u<<23)|(1u<<19)))feature(out.unsupported,"classic tree animation/premultiplied or screendoor alpha/projected UV on block "+std::to_string(index));
        if(m.alpha!=1||refraction!=0)feature(out.unsupported,"classic nonopaque/refraction shader on block "+std::to_string(index));
        if(!m.z_write||!m.z_test)feature(out.unsupported,"classic nonstandard depth state on block "+std::to_string(index));
        m.metadata=Json::Object{{"kind","embedded_nif_lighting"},{"shader_block_index",index},{"texture_set_block_index",texture_set},
            {"source_offset",b.offset},{"source_width",b.size},{"fields",fields},{"root_template_status","absent_in_bs100_default_lighting"},
            {"diffuse_tint","none in local base-color projection; lighting colors remain unconsumed"}};
        out.inline_materials[index]=std::move(m);inline_texture_refs[index]=texture_set;
        feature(out.unconsumed,"classic embedded shader lighting values on block "+std::to_string(index)+"; not engine-final lighting");
        j["block_index"]=index;j["shader_type_before_name"]=type;j["early_return"]=false;
        j["shader_flags1"]=f1;j["shader_flags2"]=f2;j["texture_set_ref"]=texture_set;j["texture_clamp"]=clamp;j["fields"]=std::move(fields);
        shader_table.push_back(std::move(j));
    }
    void classic_texture_set(Reader& r,const Block& b,uint32_t index,Json& entry,std::array<std::string,9>* authored=nullptr) {
        auto at=b.offset+r.offset();auto n=r.u32();count(r,n,4,"classic texture-set slots",32);
        // The nine-slot lighting set is the authored shape; a shorter set is read for
        // the slots it declares rather than refusing the object.
        if(n!=9)feature(out.unsupported,"classic texture-set slot count admitted:"+std::to_string(n));
        TextureSet set;set.slots=Json::array();set.fields=Json::array();
        set.fields.push_back(Json::Object{{"name","numTextures"},{"source_offset",at},{"width",4},{"value",n}});
        for(uint32_t k=0;k<n;++k) {
            auto length_at=b.offset+r.offset();auto length=r.u32();
            if(length>1024*1024)fail("resource_limit","classic texture string",length_at,"Texture string exceeds byte budget");
            auto payload_at=b.offset+r.offset();auto bytes=r.bytes(length);std::string value(bytes.begin(),bytes.end());
            if(!value.empty()&&value.back()=='\0')value.pop_back();
            if(value.find('\0')!=std::string::npos||!is_valid_utf8(value))fail("unsupported_feature","classic texture encoding",payload_at,"Only UTF-8 strings with optional terminal NUL are covered");
            const auto key="texture["+std::to_string(k)+"]";
            set.fields.push_back(Json::Object{{"name",key+".length"},{"source_offset",length_at},{"width",4},{"value",length}});
            set.fields.push_back(Json::Object{{"name",key},{"source_offset",payload_at},{"width",length},{"value",value},{"payload_hex",hex(bytes)}});
            set.slots.push_back(Json::Object{{"ordinal",k},{"declared_role",k==0?"Diffuse":k==1?"Normal":"unconsumed_shader_dependent_slot"},
                {"path",value},{"source_offset",payload_at},{"length_source_offset",length_at},{"wire_length",length},{"payload_hex",hex(bytes)},{"consumed",k==0}});
            if(authored)(*authored)[k]=value;
            if(k==0)set.diffuse=value;
            else {
                if(k==2)set.glow=value;
                if(!value.empty())feature(out.unconsumed,"classic lighting texture slot "+std::to_string(k)+": "+value);
            }
        }
        entry["fields"]=set.fields;entry["texture_slots"]=set.slots;texture_sets[index]=std::move(set);
    }
    void resolve_inline_materials() {
        for(size_t index=0;index<out.inline_materials.size();++index)if(out.inline_materials[index]) {
            auto ref=inline_texture_refs[index];
            if(ref==no_ref||blocks[ref].type!="BSShaderTextureSet"||!texture_sets[ref])
                fail("malformed_input","textureSetRef",blocks[index].offset,"Inline shader must reference a BSShaderTextureSet block");
            auto& material=*out.inline_materials[index];const auto& set=*texture_sets[ref];
            if(set.diffuse.empty())fail("missing_asset","local diffuse slot0",blocks[ref].offset,"No diffuse in texture set; no white fallback");
            material.diffuse_logical=texture_path(set.diffuse);
            if(!set.gradient.empty())out.hair_gradients.emplace(index,set.gradient);
            if(material.emissive) {
                const auto id=uint32_t(index);
                const bool own=classic_own_emit_shaders.contains(id),glow=classic_glow_shaders.contains(id);
                const auto path=set.glow.empty()?std::string{}:normalize_logical_path(texture_path(set.glow));
                if(!path.empty()&&((glow&&path.ends_with(".dds"))||(own&&path.ends_with("_g.dds"))))
                    material.emissive->logical_texture=path;
                else if(!own)material.emissive.reset();
            }
            material.metadata["texture_slots"]=set.slots;material.metadata["texture_set_fields"]=set.fields;
            if(texture_set_admitted[index]) {
                material.metadata["material_mode"]="texture_set_material_admitted_as_default";
                if(!set.normal.empty())material.metadata["slot1_normal"]=set.normal;
            }
        }
    }
    // BS130 LOD shapes carry the ordinary BSTriShape vertex/index stream plus one
    // shape-specific tail. BSMeshLODTriShape appends one triangle count per LOD band;
    // BSSubIndexTriShape appends a prime counter, a flat segment table and no nested
    // subsegments in the qualified form. Both are admitted through the ordinary shape
    // reader because the tail never changes which bytes are geometry: the projection
    // draws the complete stored triangle stream and does not select a band by distance,
    // so the extra words stay metadata. That degradation is named in the evidence.
    void lod_trishape(Reader& r,const Block& b,Object& o,uint32_t index) {
        shape(r,b,o,index,av(r,b,o,index));
        auto& s=out.shapes.back();
        const auto triangles=s.indices.size()/3;
        Json record=Json::Object{{"block_type",b.type},{"triangles",triangles},{"draw_policy","full_detail_no_band_selection"}};
        const auto at=b.offset+r.offset();
        if(b.type=="BSMeshLODTriShape") {
            Json counts=Json::array();uint64_t sum=0;
            for(int band=0;band<3;++band){const auto n=r.u32();sum+=n;counts.push_back(n);}
            if(sum!=triangles)fail("malformed_input","lod triangle counts",at,"The three LOD triangle counts must sum to the stored triangle count");
            record["lod_triangle_counts"]=std::move(counts);
        } else {
            // A skinned BS130 shape keeps a tail this reader does not interpret yet.
            // Measured on Fallout 4 MaleBody/MaleHands: the bytes after the index stream
            // carry authored strings and no qualified 16-byte row table, so the
            // LOD-terrain layout below does not describe them. Only a shape that names a
            // skin block may record its tail as unparsed; every other shape keeps the
            // strict checks byte-for-byte, and the geometry itself is unaffected.
            subindex_tail(r,s.indices.size(),triangles,o.skin_ref!=no_ref,record);
        }
        s.metadata["lod_trishape"]=std::move(record);
        feature(out.unconsumed,"lod_trishape_admitted_full_detail");
    }
    // Parse the qualified BSSubIndexTriShape tail (prime counter + flat segment table).
    // Returns false only for a skinned shape whose tail does not match that layout: the
    // reader rolls back and leaves the tail recorded but not interpreted.
    bool subindex_tail(Reader& r,size_t index_count,size_t triangles,bool allow_unparsed,Json& record) {
        const auto start=r.offset();
        try {
            const auto primes=r.u32();const auto segments=r.u32();const auto total=r.u32();
            count(r,segments,16,"LOD sub-index segments",64);
            if(total!=segments)fail("malformed_input","LOD sub-index segment count",start,"Declared total segments must equal the segment count");
            size_t covered=0;Json rows=Json::array();
            for(uint32_t k=0;k<segments;++k) {
                const auto row_at=r.offset();
                const auto start_index=r.u32();const auto primitives=r.u32();const auto parent=r.i32();const auto subs=r.u32();
                const auto span=checked_multiply(primitives,3,"LOD sub-index segment span");
                if(start_index!=covered||span>index_count-covered)
                    fail("malformed_input","LOD sub-index segment span",row_at,"Segments must cover the stored index stream once, in order");
                if(subs)fail("unsupported_feature","LOD sub-index subsegments",row_at,"Nested sub-index segments are not covered");
                covered+=span;
                rows.push_back(Json::Object{{"start_index",start_index},{"primitive_count",primitives},{"parent_array_index",parent},{"subsegment_count",subs}});
            }
            if(covered!=index_count)fail("malformed_input","LOD sub-index coverage",start,"Segments do not cover the stored index stream");
            record["prime_counter"]=primes;record["segments"]=std::move(rows);
            if(primes!=2*triangles)record["prime_counter_status"]="recorded_unchecked";
            return true;
        } catch(const Error&) {
            if(!allow_unparsed)throw;
        }
        r.seek(start);
        record["tail_status"]="skinned_shape_tail_unparsed";
        record["tail_bytes"]=r.remaining();
        feature(out.unconsumed,"skinned_shape_tail_unparsed:"+std::to_string(r.remaining())+" bytes");
        r.skip(r.remaining());
        return false;
    }
    // BSSkin::Instance names the bone order and the block holding their bind transforms;
    // BSSkin::BoneData holds one NiTransform per bone in that order (nif.xml
    // BSSkinBoneTrans = NiBound, Matrix33, Vector3, float: 16+36+12+4 = 68 bytes).
    void fo4_skin_block(Reader& r,const Block& b,uint32_t index,Json& entry) {
        if(b.type=="BSSkin::Instance") {
            auto skeleton=ref(r,b.offset,"BSSkin skeleton root");auto data=ref(r,b.offset,"BSSkin bone data");
            auto n=r.u32();count(r,n,4,"BSSkin bones",4096);
            std::vector<uint32_t> bones;bones.reserve(n);auto list=Json::array();
            for(uint32_t k=0;k<n;++k){auto bone=ref(r,b.offset,"BSSkin bone");bones.push_back(bone);list.push_back(bone);}
            auto scales=r.u32();count(r,scales,12,"BSSkin bone scales",4096);
            auto scale_values=Json::array();
            for(uint32_t k=0;k<scales;++k)scale_values.push_back(vector_json(Vec3{finite(r),finite(r),finite(r)}));
            if(data==no_ref)fail("malformed_input","BSSkin bone data",b.offset,"A skin instance must name its bone transform block");
            fo4_skin_bones[index]=std::move(bones);fo4_skin_data[index]=data;
            entry["status"]="BSSkin instance: bone order plus the bone transform block it names";
            entry["skeleton_root"]=skeleton;entry["bone_data"]=data;entry["bones"]=std::move(list);
            entry["bone_scales"]=std::move(scale_values);
        } else {
            auto n=r.u32();count(r,n,68,"BSSkin bone transforms",4096);
            std::vector<Mat4> rows;rows.reserve(n);auto bounds=Json::array();
            for(uint32_t k=0;k<n;++k) {
                const auto at=b.offset+r.offset();
                Vec3 center{finite(r),finite(r),finite(r)};auto radius=finite(r);
                std::array<float,9> rotation{};for(auto& v:rotation)v=finite(r);
                Vec3 translation{finite(r),finite(r),finite(r)};auto scale=finite(r);
                rows.push_back(make_nif_transform(translation,rotation,scale));
                bounds.push_back(Json::Object{{"source_offset",at},{"center",vector_json(center)},{"radius",radius}});
            }
            fo4_bone_data[index]=std::move(rows);
            entry["status"]="BSSkin bone transforms: NiBound 16, Matrix33 36, Vector3 12, float scale 4 (68 bytes per bone)";
            entry["bone_bounds"]=std::move(bounds);
        }
        // The bind pose is what this reader draws: the transforms are evaluated per
        // shape in resolve_fo4_skinned_shapes, not refused here.
        feature(out.unconsumed,"skinned_geometry_admitted_bind_pose:"+b.type+" at block "+std::to_string(index));
    }
    void read_blocks() {
        for(uint32_t index=0;index<blocks.size();++index) {
            const auto& b=blocks[index];auto& o=objects[index];Reader r(std::span(file.bytes).subspan(b.offset,b.size),b.type);
            Json entry=Json::Object{{"block_index",index},{"type",b.type},{"source_offset",b.offset},{"size",b.size},{"sha256",sha256(std::span(file.bytes).subspan(b.offset,b.size))}};
            try {
                // BSTreeNode/BSMultiBoundNode/NiBillboardNode derive from NiNode and put
                // their children in the same slot, so the walk reaches a standing tree's
                // shapes through its tree-node root. Their type-specific tails (bone refs,
                // the multi-bound ref) are named as a block tail by the generic check
                // below instead of being interpreted.
                if(b.type=="NiNode"||b.type=="BSFadeNode"||b.type=="BSOrderedNode"||b.type=="NiSwitchNode"||
                    b.type=="BSTreeNode"||b.type=="BSMultiBoundNode"||b.type=="NiBillboardNode"||
                    b.type=="BSLeafAnimNode"||b.type=="BSBlastNode") {
                    o.node=true;auto j=av(r,b,o,index);auto n=r.u32();count(r,n,4,"node children");auto children=Json::array();
                    if(b.type=="BSLeafAnimNode")feature(out.unsupported,"static_leaf_node:block "+std::to_string(index));
                    for(uint32_t k=0;k<n;++k){auto child=ref(r,b.offset,"node child");o.children.push_back(child);children.push_back(child);}
                    if(profile.node_effects) {
                        auto at=b.offset+r.offset();auto effects=r.u32();count(r,effects,4,"node effect refs");auto refs=Json::array();
                        for(uint32_t k=0;k<effects;++k)refs.push_back(ref(r,b.offset,"node effect"));
                        j["effect_refs_source_offset"]=at;j["effect_refs"]=std::move(refs);
                        if(effects)fail("unsupported_feature","node effect refs",at,"Active node effects are not static base-color draws");
                    }
                    if(b.type=="BSBlastNode") {
                        if(r.remaining()!=3)fail("unsupported_feature","blast node metadata",b.offset+r.offset(),"Unexpected blast node extent");
                        r.skip(3);feature(out.unsupported,"static_blast_node:block "+std::to_string(index));
                    }
                    j["block_index"]=index;j["children"]=std::move(children);node_table.push_back(std::move(j));
                } else if(b.type=="BSTriShape"||(profile.bs_version==100&&b.type=="BSDynamicTriShape"))shape(r,b,o,index,av(r,b,o,index));
                else if(b.type=="BSMeshLODTriShape"||b.type=="BSSubIndexTriShape")lod_trishape(r,b,o,index);
                else if(b.type=="NiTriShape"||b.type=="NiTriStrips"||b.type=="BSLODTriShape")classic_shape(r,b,o,index,av(r,b,o,index));
                else if(b.type=="NiTriShapeData"||b.type=="NiTriStripsData") {
                    // Read by resolve_classic_shapes; the block itself carries no state.
                    feature(out.unconsumed,"opaque "+b.type+" block "+std::to_string(index));
                    r.skip(r.remaining());
                }
                else if(b.type=="NiSkinInstance"||(profile.bs_version==100&&b.type=="BSDismemberSkinInstance")) {
                    // Data, partition and skin-transform refs plus the bone list; only
                    // the partition binding is needed for a bind-pose projection.
                    auto data=ref(r,b.offset,"skin data");auto partition=ref(r,b.offset,"skin partition");
                    auto transform=ref(r,b.offset,"skin transform");auto bones=r.u32();
                    skin_instances.emplace(index,std::array<uint32_t,3>{data,partition,transform});
                    count(r,bones,4,"skin bone references");
                    for(uint32_t bone=0;bone<bones;++bone)skin_bones[index].push_back(ref(r,b.offset,"skin bone"));
                    if(b.type=="BSDismemberSkinInstance") {
                        const auto n=r.u32();count(r,n,4,"dismember body parts");
                        if(r.remaining()!=size_t(n)*4)fail("malformed_input","dismember parts",b.offset+r.offset(),"Unexpected body-part list extent");
                        entry["body_part_count"]=n;
                    }
                    r.skip(r.remaining());
                }
                else if(b.type=="BSSkin::Instance"||b.type=="BSSkin::BoneData") {
                    // FO4 keeps a skinned mesh's geometry inline in the shape and puts the
                    // bone transforms beside it in BSSkin::Instance / BSSkin::BoneData. The
                    // bind pose is the static projection, so both blocks are read here and
                    // composed per shape once the node hierarchy is known.
                    fo4_skin_block(r,b,index,entry);
                }
                else if(b.type=="BSLightingShaderProperty") {
                    if(profile.embedded_material)classic_shader(r,b,o,index);else shader(r,b,o,index);
                } else if(b.type=="BSEffectShaderProperty"&&!profile.embedded_material) {
                    const auto authored=name(r,b.offset);auto key=authored;
                    for(char& c:key)if(c>='A'&&c<='Z')c=char(c-'A'+'a');
                    if(key.ends_with(".bgem"))out.material_names[index]=normalize_authored_material_path(authored);
                    else feature(out.unsupported,"NIF block type "+b.type+" at "+std::to_string(index));
                    r.skip(r.remaining());
                } else if(b.type=="BSLightingShaderPropertyColorController"&&profile.embedded_material) {
                    // A color animation does not change static membership.
                    feature(out.unconsumed,"controller_ignored:BSLightingShaderPropertyColorController:block "+std::to_string(index));
                    r.skip(r.remaining());
                }
                // The pivot for animated eye tracking is not a drawable mesh. The
                // static FaceGen preview still uses the eye's authored geometry.
                else if(b.type=="BSEyeCenterExtraData"&&profile.bs_version==130) {
                    feature(out.unconsumed,"eye_tracking_not_evaluated:block "+std::to_string(index));
                    r.skip(r.remaining());
                }
                else if(b.type=="NiSkinData"||b.type=="NiSkinPartition"||b.type=="BSBehaviorGraphExtraData"||
                    b.type=="BSMultiBound"||b.type=="BSMultiBoundOBB"||b.type=="BSMultiBoundAABB"||
                    b.type=="NiParticleSystem"||inert_particle_block(b.type)) {
                    // Inert for a static bind-pose projection: a partition's geometry is
                    // read by resolve_skinned_shapes, the rest is skin weights, animation
                    // metadata and the whole particle subsystem, which a still draw never
                    // evaluates. Each block is named in the unconsumed evidence.
                    feature(out.unconsumed,"opaque "+b.type+" block "+std::to_string(index));
                    r.skip(r.remaining());
                }
                else if(b.type=="BSXFlags") {auto key=name(r,b.offset);auto value=r.u32();entry["name"]=key;entry["value"]=value;entry["status"]="unconsumed extra data";}
                else if(b.type=="BSShaderTextureSet") {
                    if(profile.embedded_material)classic_texture_set(r,b,index,entry);
                    else {
                        auto n=r.u32();count(r,n,4,"texture-set strings",32);auto paths=Json::array();
                        TextureSet set;set.slots=Json::array();set.fields=Json::array();
                        for(uint32_t k=0;k<n;++k) {
                            auto value=r.sized_string();paths.push_back(value);
                            const char* role=k==0?"Diffuse":k==1?"Normal":"unconsumed_shader_dependent_slot";
                            set.slots.push_back(Json::Object{{"ordinal",k},{"declared_role",role},{"path",value},{"consumed",k<=1}});
                            if(k==0)set.diffuse=value;
                            else if(k==1)set.normal=value;
                            else if(k==3)set.gradient=value;
                        }
                        entry["paths"]=std::move(paths);
                        entry["status"]="texture-set slots; slot0 diffuse and slot1 normal admitted for tile materials";
                        entry["texture_slots"]=set.slots;texture_sets[index]=std::move(set);
                    }
                } else {
                    const bool collision=b.type.starts_with("bhk");entry["status"]=collision?"opaque collision/physics; not a draw":"unsupported opaque block";
                    if(collision)feature(out.unconsumed,"opaque "+b.type+" block "+std::to_string(index));
                    else feature(out.unsupported,"NIF block type "+b.type+" at "+std::to_string(index));
                    r.skip(r.remaining());
                }
                // A block whose declared size exceeds what this reader consumed is degraded, not
    // fatal: the shader families carry subtype-specific tails (glow/parallax/env
    // map/emissive blocks) that the single-layer projection does not use. Skip the
    // rest of the block and name what was left behind.
    if(r.remaining())feature(out.unsupported,"block_tail_admitted_as_default:"+b.type+":"+std::to_string(r.remaining()));
            }catch(const Error& e){throw Error(e.code(),e.what(),Json::Object{{"logical_path",file.source.logical_path},{"block_index",index},{"block_source_offset",b.offset},{"detail",e.context()}});}
            table.push_back(std::move(entry));
        }
    }
    template<class Land, bool alternate_land_spelling=false>
    Land terrain(std::optional<Fo4TerrainWaterShape>* water_output=nullptr,
                 SkyrimTerrainWater* bs100_water_output=nullptr) {
        constexpr bool fo4=std::is_same_v<Land,Fo4TerrainLand>;
        static_assert(fo4||std::is_same_v<Land,SkyrimTerrainLand>);
        // Read only the closed chunk/land binding and its optional authored
        // WATER branch. This does not enroll either dialect in read_nif().
        read_table();
        if constexpr(fo4) {
            if(out.metadata["groups"]!=Json::array())fail("unsupported_feature","BTR FO4 groups",0,"External block grouping is not covered");
        }
        std::vector<bool> seen(blocks.size());
        auto claim=[&](uint32_t i,std::string_view type)->Reader {
            if(i==no_ref||i>=blocks.size())fail("malformed_input","BTR block ref",0,"Missing required BTR block reference");
            if(blocks[i].type!=type)fail("unsupported_feature","BTR block type",blocks[i].offset,"Unexpected BTR binding type");
            if(seen[i])fail("malformed_input","BTR block ref",blocks[i].offset,"Aliased or cyclic BTR binding");
            seen[i]=true;
            return Reader(std::span(file.bytes).subspan(blocks[i].offset,blocks[i].size),blocks[i].type);
        };
        auto end=[&](Reader& r,uint32_t i) {
            if(r.remaining())fail("unsupported_feature",blocks[i].type,blocks[i].offset+r.offset(),"Uninterpreted BTR block tail");
        };
        auto terrain_av=[&](Reader& r,uint32_t i) {
            auto j=av(r,blocks[i],objects[i],i);
            if(j["flags"]!=Json(14u)||j["extra_data_refs"]!=Json::array()||j["controller"]!=Json(no_ref)||j["collision"]!=Json(no_ref))
                fail("unsupported_feature","BTR AV object",blocks[i].offset,"Unqualified active AVObject flags or dependencies");
            return j;
        };
        auto node=[&](uint32_t i,std::string_view authored,size_t max_children) {
            auto r=claim(i,"BSMultiBoundNode");terrain_av(r,i);
            if(objects[i].name!=authored)fail("unsupported_feature","BTR node name",blocks[i].offset,"Unexpected authored terrain node name");
            const auto n=r.u32();count(r,n,4,"BTR children",max_children);
            if(!n)fail("malformed_input","BTR children",blocks[i].offset,"Missing terrain node children");
            std::vector<uint32_t> children;
            for(uint32_t k=0;k<n;++k)children.push_back(ref(r,blocks[i].offset,"BTR child"));
            if(profile.node_effects&&r.u32())fail("unsupported_feature","BTR node effects",blocks[i].offset+r.offset()-4,"Active node effects are not part of the terrain slice");
            const auto bound=ref(r,blocks[i].offset,"BTR multi-bound");
            // Bethesda writes bound mode 1; LODGen-authored terrain (xLODGen) writes 0. Both carry
            // the same BSMultiBound -> BSMultiBoundAABB chain that is validated below, and any
            // other value still fails closed instead of being guessed.
            const auto bound_mode=r.u32();
            if(bound_mode!=1&&bound_mode!=0)
                fail("unsupported_feature","BTR bound mode",blocks[i].offset+r.offset()-4,"Unqualified terrain bound mode");
            end(r,i);
            auto br=claim(bound,"BSMultiBound");const auto aabb=ref(br,blocks[bound].offset,"BTR AABB");end(br,bound);
            auto box=claim(aabb,"BSMultiBoundAABB");
            for(unsigned k=0;k<6;++k) {
                const float value=finite(box);
                if(k>=3&&value<0)fail("malformed_input","BTR AABB extent",blocks[aabb].offset+box.offset()-4,"Negative BTR bound extents");
            }
            end(box,aabb);
            return std::pair{std::move(children),bound};
        };
        if(roots.size()!=1)fail("unsupported_feature","BTR roots",0,"A BTR terrain slice requires exactly one footer root");
        Land result;
        result.root_block=roots.front();auto [children,bound]=node(result.root_block,"chunk",fo4?64:2);
        result.bound_block=bound;
        uint32_t land=no_ref;
        for(auto i:children) {
            if(i==no_ref)fail("malformed_input","BTR child",blocks[result.root_block].offset,"Missing BTR chunk child reference");
            if(blocks[i].type=="BSTriShape"&&land==no_ref){land=i;continue;}
            if(blocks[i].type!="BSMultiBoundNode"||result.has_water) {
                // A generator may add chunk children the stock binding does not have. They are not
                // interpreted; the tile keeps its authored land and its one WATER branch.
                if constexpr(fo4) {result.ignored_children.push_back(blocks[i].type);continue;}
                fail("unsupported_feature","BTR chunk children",blocks[i].offset,"Only one land and one optional authored WATER sibling are covered");
            }
            result.has_water=true;result.water_root=i;
            // Only a caller that asked for water geometry gates on the authored payload. A land
            // read still records the branch, but an unknown WATER layout (xLODGen writes one) is
            // dropped and reported instead of failing the whole LOD tile. `malformed_input` still
            // aborts: a broken file is not a layout difference.
            auto read_water=[&]{
            // A generator may split the WATER branch into several children; the payload gate below
            // is what decides whether they are decoded or dropped, not the child count.
            auto [water_children,water_bound]=node(i,"WATER",64);(void)water_bound;
            for(auto w:water_children) {
                if(w==no_ref)fail("malformed_input","BTR water child",blocks[i].offset,"Missing WATER child reference");
                if constexpr(fo4) {
                    // Both BS130 layouts are closed under the authored WATER
                    // node and own their effect. Neither supplies a draw.
                    const bool ordinary=blocks[w].type=="BSTriShape";
                    auto wr=claim(w,ordinary?"BSTriShape":"BSSubIndexTriShape");terrain_av(wr,w);
                    if(!objects[w].name.empty())fail("unsupported_feature","BTR FO4 water name",blocks[w].offset,"Unqualified BS130 water child name");
                    for(unsigned k=0;k<4;++k)finite(wr);
                    const auto skin=ref(wr,blocks[w].offset,"BTR water skin"), effect=ref(wr,blocks[w].offset,"BTR water effect"), alpha=ref(wr,blocks[w].offset,"BTR water alpha");
                    if(skin!=no_ref||alpha!=no_ref)fail("unsupported_feature","BTR FO4 water dependencies",blocks[w].offset,"Unqualified water skin or alpha dependency");
                    const auto descriptor=wr.u64();const auto triangles=wr.u32(),vertices=uint32_t(wr.u16()),bytes=wr.u32();
                    const auto expected_bytes=checked_multiply(vertices,8,"BTR water vertices")+checked_multiply(triangles,6,"BTR water triangles");
                    // The ordinary stock layout has no segment tail. The
                    // preexisting subindexed arm retains its exact tail gate.
                    if(descriptor!=0x0000100000000002ULL||!triangles||!vertices||bytes!=expected_bytes||bytes>wr.remaining()||wr.remaining()-bytes!=(ordinary?0:268))
                        fail("unsupported_feature","BTR FO4 water layout",blocks[w].offset+wr.offset(),"Unqualified BS130 water payload or segmentation extent");
                    if(ordinary||water_output){
                        auto* projection=water_output?&water_output->emplace():nullptr;
                        if(projection){
                            projection->ancestry={result.root_block,i,w};
                            projection->local_matrices={objects[result.root_block].local,objects[i].local,objects[w].local};
                            const auto& m=projection->local_matrices;
                            projection->source_world=multiply(multiply(m[0],m[1]),m[2]);
                            projection->positions.reserve(vertices);projection->opaque_fourth_halfword.reserve(vertices);
                            projection->indices.reserve(size_t(triangles)*3);
                        }
                        for(uint32_t v=0;v<vertices;++v){
                            auto component=[&]{const auto value=wr.f16();if(!std::isfinite(value))
                                fail("malformed_input","BTR FO4 water vertex",blocks[w].offset+wr.offset()-2,ordinary?"Nonfinite ordinary WATER position":"Nonfinite segmented WATER position");return value;};
                            const Vec3 position{component(),component(),component()};const auto word=wr.u16();
                            if(projection){projection->positions.push_back(position);projection->opaque_fourth_halfword.push_back(word);}
                        }
                        for(size_t k=0;k<size_t(triangles)*3;++k){
                            const auto index=wr.u16();if(index>=vertices)
                                fail("malformed_input","BTR FO4 water index",blocks[w].offset+wr.offset()-2,ordinary?"Ordinary WATER triangle index exceeds vertex count":"Segmented WATER triangle index exceeds vertex count");
                            if(projection)projection->indices.push_back(index);
                        }
                        if(!ordinary&&projection){
                            const auto at=blocks[w].offset+wr.offset();
                            projection->raw_first_counter=wr.u32(); // observed word, not a draw count
                            const auto n=wr.u32(),total=wr.u32();
                            if(n!=16||total!=n||wr.remaining()!=size_t(n)*16)
                                fail("unsupported_feature","BTR FO4 water segment header",at,"Only the qualified 16-row flat WATER table is covered");
                            size_t covered=0;
                            for(uint32_t k=0;k<n;++k){
                                const auto row=blocks[w].offset+wr.offset();
                                Fo4TerrainWaterSegment segment{wr.u32(),wr.u32(),wr.i32(),wr.u32()};
                                if(segment.parent_array_index!=-1||segment.subsegment_count)
                                    fail("unsupported_feature","BTR FO4 water subsegments",row,"Nested or parented WATER segments are not covered");
                                const auto extent=checked_multiply(segment.primitive_count,3,"BTR WATER segment span");
                                if((extent?segment.start_index!=covered:segment.start_index!=0)||extent>projection->indices.size()-covered)
                                    fail("malformed_input","BTR FO4 water segment span",row,"WATER segments must cover the flat index stream once, in order");
                                covered+=extent;projection->segments.push_back(segment);
                            }
                            if(covered!=projection->indices.size())
                                fail("malformed_input","BTR FO4 water segment coverage",at,"WATER segments do not cover all triangle indices");
                        }
                        end(wr,w);
                    }
                    auto eff=claim(effect,"BSEffectShaderProperty");Object object;
                    auto binding=net(eff,blocks[effect].offset,object,effect);
                    if(!object.name.empty()||binding["extra_data_refs"]!=Json::array()||binding["controller"]!=Json(no_ref)||eff.remaining()!=92)
                        fail("unsupported_feature","BTR FO4 water effect",blocks[effect].offset,"Unqualified BS130 effect metadata");
                    if(ordinary||water_output){
                        constexpr std::string_view stock_effect="000000800100000000000000000000000000803f0000803f0000000003ff0000000000000000000000000000000000000000803f0000803f0000803f0000803f0000803f0000c842000000000000000000000000000000000000803f";
                        if(hex(eff.bytes(92))!=stock_effect)
                            fail("unsupported_feature",ordinary?"BTR FO4 ordinary water effect":"BTR FO4 segmented water effect",blocks[effect].offset+12,ordinary?"Effect differs from the qualified ordinary WATER payload":"Effect differs from the qualified segmented WATER payload");
                        end(eff,effect);
                        if(water_output){
                            auto& projection=water_output->value();
                            projection.effect_block=effect;projection.effect_source_offset=blocks[effect].offset;
                            projection.effect_bytes=blocks[effect].size;
                            projection.effect_raw_hex=hex(std::span(file.bytes).subspan(projection.effect_source_offset,projection.effect_bytes));
                        }
                    }
                    result.water_effects.push_back(effect);
                } else if(bs100_water_output) {
                    // Ordinary and segmented branches are mutually exclusive. Keep the
                    // validated source child order, never append partially to a JSON reply.
                    const bool segmented=blocks[w].type=="BSSubIndexTriShape";
                    if(segmented ? (water_children.size()>3 || bs100_water_output->water.has_value() || out.metadata["groups"]!=Json::array())
                                 : (water_children.size()!=1 || blocks[w].type!="BSTriShape"))
                        fail("unsupported_feature","BTR BS100 WATER shape",blocks[w].offset,"Unqualified ordinary, segmented or mixed WATER child group");
                    auto wr=claim(w,segmented?"BSSubIndexTriShape":"BSTriShape");
                    if(segmented){auto probe=wr;if(probe.u32()!=no_ref)
                        fail("unsupported_feature","BTR BS100 segmented WATER name",blocks[w].offset,"Expected a null name reference");}
                    terrain_av(wr,w);
                    if(!objects[w].name.empty() && objects[w].name!="WATER")
                        fail("unsupported_feature","BTR WATER shape name",blocks[w].offset,"Expected unnamed or explicitly named WATER shape");
                    for(unsigned k=0;k<4;++k)finite(wr);
                    const auto skin=ref(wr,blocks[w].offset,"BTR water skin"),shader=ref(wr,blocks[w].offset,"BTR water shader"),alpha=ref(wr,blocks[w].offset,"BTR water alpha");
                    if(skin!=no_ref||shader!=no_ref||alpha!=no_ref)
                        fail("unsupported_feature","BTR BS100 WATER dependencies",blocks[w].offset,"Water skin, shader or alpha is not in the qualified layout");
                    const auto desc=wr.u64();const auto triangles=wr.u16(),vertices=wr.u16();const auto payload=wr.u32();
                    constexpr size_t vertex_stride=16;
                    constexpr size_t segmented_tail=4+16*(1+4+4); // count, then 16 packed BS100 rows
                    if(desc!=0x0000100000000004ULL || !triangles || !vertices ||
                       payload!=size_t(vertices)*vertex_stride+size_t(triangles)*6 ||
                       wr.remaining()!=size_t(payload)+4+(segmented?segmented_tail:0))
                        fail("unsupported_feature","BTR BS100 WATER layout",blocks[w].offset+wr.offset(),"Unqualified descriptor, counts or payload extent");
                    SkyrimTerrainWaterShape projection;
                    projection.ancestry={result.root_block,i,w};
                    projection.local_matrices={objects[result.root_block].local,objects[i].local,objects[w].local};
                    projection.source_world=multiply(multiply(projection.local_matrices[0],projection.local_matrices[1]),projection.local_matrices[2]);
                    for(float x:projection.source_world.m)if(!std::isfinite(x))
                        fail("malformed_input","BTR BS100 WATER matrix",blocks[w].offset,"Composed transform is nonfinite");
                    projection.positions.reserve(vertices);
                    for(uint32_t k=0;k<vertices;++k){projection.positions.push_back({finite(wr),finite(wr),finite(wr)});wr.u32();}
                    projection.indices.reserve(size_t(triangles)*3);
                    for(uint32_t k=0;k<uint32_t(triangles)*3;++k){const auto index=wr.u16();if(index>=vertices)
                        fail("malformed_input","BTR BS100 WATER index",blocks[w].offset+wr.offset()-2,"WATER index exceeds vertex count");projection.indices.push_back(index);}
                    if(wr.u32()!=0)fail("unsupported_feature","BTR BS100 WATER tail",blocks[w].offset+wr.offset()-4,"Unqualified particle data");
                    if(segmented){
                        const auto at=blocks[w].offset+wr.offset();
                        auto& rows=projection.segments.emplace();
                        if(wr.u32()!=rows.size())fail("unsupported_feature","BTR BS100 segment count",at,"Expected exactly sixteen packed BS100 segments");
                        bool covered=false;
                        for(auto& row:rows){
                            const auto row_at=blocks[w].offset+wr.offset();
                            row={wr.u8(),wr.u32(),wr.u32()};
                            if(row.flags!=0 || row.start_index!=0)
                                fail("unsupported_feature","BTR BS100 segment flags/start",row_at+(row.flags?0:1),"Only zero flags and zero start index are qualified");
                            if(row.triangle_count){
                                if(covered || row.triangle_count!=triangles)
                                    fail("malformed_input","BTR BS100 segment coverage",row_at+5,"One active segment must cover exactly the original triangles");
                                covered=true;
                            }
                        }
                        if(!covered)fail("malformed_input","BTR BS100 segment coverage",at,"No segment covers the declared triangles");
                    }
                    end(wr,w);
                    if(segmented)bs100_water_output->segmented_shapes.push_back(std::move(projection));
                    else bs100_water_output->water=std::move(projection);
                } else if(blocks[w].type=="BSTriShape") {
                    auto wr=claim(w,"BSTriShape");uint32_t raw_name{};
                    const auto authored=name(wr,blocks[w].offset,&raw_name);
                    // The reachable WATER node owns the classification. Real
                    // LOD8 uses an ordinary BSTriShape with a null Name ref.
                    if(raw_name!=no_ref&&authored!="WATER")
                        fail("unsupported_feature","BTR WATER shape name",blocks[w].offset,"Ordinary shape in WATER must be unnamed or explicitly WATER");
                } else (void)claim(w,"BSSubIndexTriShape");
                // Classified water never contributes vertices, indices or materials to land.
                result.water_shapes.push_back(w);
            }
            };
            const bool decode_water=water_output!=nullptr||bs100_water_output!=nullptr;
            if(decode_water) read_water();
            else {
                try { read_water(); }
                catch(const Error& e) {
                    if(std::string(e.code())!="unsupported_feature") throw;
                    result.water_ignored=e.what();
                    result.water_shapes.clear();
                    if constexpr(fo4) result.water_effects.clear();
                }
            }
        }
        if(land==no_ref)fail("unsupported_feature","BTR land",blocks[result.root_block].offset,"Missing land BSTriShape under chunk");
        auto geometry=claim(land,"BSTriShape");auto av_json=terrain_av(geometry,land);
        // Stock BS100 tiles in both editions spell this direct chunk child "Land" or "land".
        // Admit only those exact spellings, without relaxing geometry or WATER checks.
        const auto& authored_land_name=objects[land].name;
        if(authored_land_name!=(fo4?"Land":"land")&&!(alternate_land_spelling&&authored_land_name=="Land"))
            fail("unsupported_feature","BTR land name",blocks[land].offset,"Selected shape is not authored land");
        shape(geometry,blocks[land],objects[land],land,std::move(av_json),true);end(geometry,land);
        if(!out.unsupported.empty())fail("unsupported_feature","BTR land dependencies",blocks[land].offset,"Land has unsupported active geometry dependencies");
        auto& selected=out.shapes.front();auto s=selected.shader;
        auto sh=claim(s,"BSLightingShaderProperty");
        if(sh.u32()!=18)fail("unsupported_feature","BTR land shader type",blocks[s].offset,"Only authored subtype-18 LOD land metadata is covered");
        uint32_t shader_name{};
        const auto material_name=name(sh,blocks[s].offset,&shader_name);
        if((fo4?!material_name.empty():shader_name!=no_ref)||sh.u32()!=0||sh.u32()!=no_ref)
            fail("unsupported_feature","BTR shader dependencies",blocks[s].offset,"Active shader Name, extras or controller are not covered");
        result.shader_flags1=sh.u32();result.shader_flags2=sh.u32();
        result.shader_uv_offset={finite(sh),finite(sh)};result.shader_uv_scale={finite(sh),finite(sh)};
        const auto tex=ref(sh,blocks[s].offset,"BTR texture set");
        // Only the qualified per-dialect tail extent is admitted; it is not
        // interpreted as shader behavior.
        if(sh.remaining()!=(fo4?96:56))fail("unsupported_feature","BTR shader tail",blocks[s].offset+sh.offset(),"Unqualified subtype-18 tail length");
        auto ts=claim(tex,"BSShaderTextureSet");
        if constexpr(fo4) {
            // Bethesda writes ten BS130 texture slots; LODGen-authored terrain writes two (diffuse
            // and normal). The slot ORDER is what the material reads, not the table size, so any
            // authored count up to the table is admitted and the unused tail stays empty. Zero
            // slots is still refused, and the primary-slot gate below still demands slots 0 and 1.
            const auto authored_slots=ts.u32();
            if(authored_slots<1||authored_slots>result.texture_slots.size())
                fail("unsupported_feature","BTR FO4 texture slots",blocks[tex].offset,"Expected a BS130 texture slot count inside the authored table");
            for(size_t k=0;k<result.texture_slots.size();++k) {
                if(k>=authored_slots)continue;
                auto& slot=result.texture_slots[k];
                slot=ts.sized_string();
                if(slot.find('\0')!=std::string::npos)fail("unsupported_feature","BTR FO4 texture encoding",blocks[tex].offset,"Embedded NUL in authored texture path");
            }
        } else {
            auto texture_entry=Json::object();classic_texture_set(ts,blocks[tex],tex,texture_entry,&result.texture_slots);
        }
        end(ts,tex);
        for(size_t k=0;k<result.texture_slots.size();++k) {
            if(result.texture_slots[k].empty()) {
                if(k<2)fail("unsupported_feature","BTR primary texture slots",blocks[tex].offset,"Missing authored diffuse or normal slot");
                continue;
            }
            auto key=normalize_logical_path(result.texture_slots[k]);
            if(key.starts_with("data/"))key.erase(0,5);
            if(!key.starts_with("textures/")||!key.ends_with(".dds"))
                fail("unsupported_feature","BTR texture key",blocks[tex].offset,"Requires an authored textures/...dds logical key");
            result.texture_keys[k]=std::move(key);
        }
        // A generator may carry blocks outside the stock land/WATER binding (xLODGen appends
        // helper blocks). They are recorded by type and not interpreted; an unknown block can no
        // longer cost the whole LOD tile. Skyrim keeps the strict closure gate.
        for(size_t index=0;index<seen.size();++index) {
            if(seen[index])continue;
            if constexpr(fo4) {result.ignored_blocks.push_back(blocks[index].type);continue;}
            fail("unsupported_feature","BTR block closure",0,"Unqualified blocks outside the land and WATER binding");
        }
        result.land_block=land;result.shader_block=s;result.texture_set_block=tex;
        result.source_world=multiply(objects[result.root_block].local,selected.local);
        result.vertices=std::move(selected.vertices);result.indices=std::move(selected.indices);
        return result;
    }
    Fo4ObjectLod object_lod(bool partial=false) {
        // Reuse the same bounded table, AV and vertex/index readers. Only the
        // compiled object-LOD branch topology and its metadata are new here.
        read_table();
        if(roots.size()!=1||out.metadata["groups"]!=Json::array())
            fail("unsupported_feature","BTO roots/groups",0,"Expected one ungrouped FO4 object LOD hierarchy");
        enum Role { Unseen, Node, Bound, Mesh, Binding, HeldMesh, ToggleRef };
        std::vector<Role> roles(blocks.size());
        auto claim=[&](uint32_t i,std::string_view kind,Role role) {
            if(i==no_ref||i>=blocks.size())fail("malformed_input","BTO reference",0,"Missing required object LOD reference");
            const auto& b=blocks[i];
            if(b.type!=kind)fail("unsupported_feature","BTO block type",b.offset,"Unexpected object LOD binding type");
            if(roles[i]!=Unseen)fail("malformed_input","BTO reference",b.offset,"Aliased or cyclic object LOD hierarchy");
            roles[i]=role;
            return Reader(std::span(file.bytes).subspan(b.offset,b.size),b.type);
        };
        auto end=[&](const Reader& r,uint32_t i) {
            if(r.remaining())fail("unsupported_feature",blocks[i].type,blocks[i].offset+r.offset(),"Uninterpreted BTO block tail");
        };
        auto object_av=[&](Reader& r,uint32_t i,std::vector<uint32_t>* mesh_extras=nullptr) {
            auto j=av(r,blocks[i],objects[i],i,partial?mesh_extras:nullptr);
            const bool single_candidate=partial&&mesh_extras&&mesh_extras->size()==1;
            if(j["flags"]!=Json(14u)||(!single_candidate&&j["extra_data_refs"]!=Json::array())||j["controller"]!=Json(no_ref)||j["collision"]!=Json(no_ref))
                fail("unsupported_feature","BTO AV object",blocks[i].offset,"Unqualified object LOD flags or active dependencies");
            return j;
        };
        auto children=[&](uint32_t i,bool root) {
            auto r=claim(i,root?"NiNode":"BSMultiBoundNode",Node);object_av(r,i);
            const auto n=r.u32();count(r,n,4,"BTO children",64);
            if(!n)fail("unsupported_feature","BTO children",blocks[i].offset,"Empty object LOD branch");
            std::vector<uint32_t> result;
            for(uint32_t k=0;k<n;++k)result.push_back(ref(r,blocks[i].offset,"BTO child"));
            if(!root) {
                const auto bound=ref(r,blocks[i].offset,"BTO multi-bound");
                if(r.u32()!=1)fail("unsupported_feature","BTO bound mode",blocks[i].offset,"Unqualified object LOD bound mode");
                auto br=claim(bound,"BSMultiBound",Bound);auto aabb=ref(br,blocks[bound].offset,"BTO AABB");end(br,bound);
                auto box=claim(aabb,"BSMultiBoundAABB",Bound);
                for(unsigned k=0;k<6;++k){const float v=finite(box);if(k>=3&&v<0)fail("malformed_input","BTO extent",blocks[aabb].offset+box.offset()-4,"Negative AABB extent");}
                end(box,aabb);
            }
            end(r,i);return result;
        };
        struct Shader {uint32_t texture,flags1,flags2;Vec2 offset,scale;};
        struct Textures {std::array<std::string,10> slots,keys;};
        std::map<uint32_t,Shader> shaders;
        std::map<uint32_t,Textures> textures;
        std::map<uint32_t,Fo4ObjectLodAlpha> alphas;
        auto property_net=[&](Reader& r,uint32_t i) {
            Object o;auto j=net(r,blocks[i].offset,o,i);
            if(!o.name.empty()||j["extra_data_refs"]!=Json::array()||j["controller"]!=Json(no_ref))
                fail("unsupported_feature","BTO property dependencies",blocks[i].offset,"External material names and active property dependencies are not covered");
        };
        auto bind=[&](Fo4ObjectLodPart& p,uint32_t s,uint32_t a) {
            if(!shaders.contains(s)) {
                auto sr=claim(s,"BSLightingShaderProperty",Binding);
                if(sr.u32()!=0)fail("unsupported_feature","BTO lighting subtype",blocks[s].offset,"Only qualified subtype-0 object atlas metadata is covered");
                property_net(sr,s);const auto f1=sr.u32(),f2=sr.u32();const Vec2 uv{finite(sr),finite(sr)},scale{finite(sr),finite(sr)};
                const auto tx=ref(sr,blocks[s].offset,"BTO texture set");
                if(sr.remaining()!=96)fail("unsupported_feature","BTO lighting extent",blocks[s].offset+sr.offset(),"Unqualified authored shader extent");
                shaders.emplace(s,Shader{tx,f1,f2,uv,scale});
            }
            const auto& info=shaders.at(s);const auto tx=info.texture;
            if(!textures.contains(tx)) {
                auto tr=claim(tx,"BSShaderTextureSet",Binding);Textures t;
                if(tr.u32()!=t.slots.size())fail("unsupported_feature","BTO atlas slot count",blocks[tx].offset,"Expected ten BS130 texture slots");
                for(size_t k=0;k<t.slots.size();++k) {
                    auto& slot=t.slots[k];slot=tr.sized_string();if(slot.empty())continue;
                    auto key=normalize_logical_path(slot);if(key.starts_with("data/"))key.erase(0,5);
                    if(!key.starts_with("textures/")||!key.ends_with(".dds"))fail("unsupported_feature","BTO atlas key",blocks[tx].offset,"Expected an authored textures/...dds key");
                    t.keys[k]=std::move(key);
                }
                end(tr,tx);
                if(t.keys[0].empty())fail("unsupported_feature","BTO atlas slot 0",blocks[tx].offset,"No authored slot-0 atlas key");
                textures.emplace(tx,std::move(t));
            }
            p.shader_ref=s;p.texture_set_ref=tx;p.shader_flags1=info.flags1;p.shader_flags2=info.flags2;p.shader_uv_offset=info.offset;p.shader_uv_scale=info.scale;
            p.texture_slots=textures.at(tx).slots;p.texture_keys=textures.at(tx).keys;
            if(a!=no_ref) {
                if(!alphas.contains(a)) {
                    auto ar=claim(a,"NiAlphaProperty",Binding);property_net(ar,a);
                    Fo4ObjectLodAlpha alpha{a,ar.u16(),ar.u8()};end(ar,a);alphas.emplace(a,alpha);
                }
                p.alpha=alphas.at(a);
            }
        };
        std::map<uint32_t,Fo4ObjectLodToggleRef> toggles;
        auto load_toggle=[&](uint32_t extra) -> const Fo4ObjectLodToggleRef& {
            if(!toggles.contains(extra)) {
                auto r=claim(extra,"NiIntegerExtraData",ToggleRef);const auto& b=blocks[extra];
                if(name(r,b.offset)!="ToggleRefID")fail("unsupported_feature","BTO ToggleRefID name",b.offset,"Only exact ToggleRefID integer extra data can be isolated");
                const auto value=r.u32();end(r,extra);
                toggles.emplace(extra,Fo4ObjectLodToggleRef{extra,value,b.offset,hex(std::span(file.bytes).subspan(b.offset,b.size))});
            }
            return toggles.at(extra);
        };
        Fo4ObjectLod result;result.block_count=uint32_t(blocks.size());result.root_block=roots.front();
        const auto parents=children(result.root_block,true);
        for(auto parent:parents) {
            const auto leaves=children(parent,false);
            const auto ancestor=multiply(objects[result.root_block].local,objects[parent].local);
            for(auto i:leaves) {
                if(result.parts.size()+result.omitted_parts.size()==64)fail("resource_limit","BTO object shapes",0,"At most 64 object LOD parts are covered");
                std::vector<uint32_t> extras;
                auto g=claim(i,"BSSubIndexTriShape",Mesh);auto av_json=object_av(g,i,&extras);
                const auto* toggle=extras.empty()?nullptr:&load_toggle(extras.front());
                // The held mesh still has to pass the same complete geometry,
                // segment and binding validation. Only publication differs.
                shape(g,blocks[i],objects[i],i,std::move(av_json),false,true);
                if(!out.unsupported.empty())fail("unsupported_feature","BTO mesh dependencies",blocks[i].offset,"Unqualified active object geometry dependency");
                auto& s=out.shapes.back();const auto at=blocks[i].offset+g.offset();
                Fo4ObjectLodPart p;p.block_index=i;p.name=s.name;p.ancestors={result.root_block,parent};
                p.source_local=s.local;p.source_world=multiply(ancestor,s.local);
                p.raw_segment_counter=g.u32();const auto seg_count=g.u32(),seg_total=g.u32();count(g,seg_count,16,"BTO segments",64);
                if(!seg_count||seg_total!=seg_count||p.raw_segment_counter!=2*(s.indices.size()/3))
                    fail("unsupported_feature","BTO segment layout",at,"Only qualified flat segments and counter layout are covered");
                size_t covered=0;
                for(uint32_t k=0;k<seg_count;++k) {
                    Fo4ObjectLodSegment seg{g.u32(),g.u32(),g.i32(),g.u32()};
                    if(seg.parent_array_index!=-1||seg.subsegment_count)fail("unsupported_feature","BTO subsegment layout",at,"Subsegments are not covered");
                    const auto span=checked_multiply(seg.primitive_count,3,"BTO segment span");
                    if((span&&seg.start_index!=covered)||(!span&&seg.start_index&&seg.start_index!=covered)||span>s.indices.size()-covered)
                        fail("malformed_input","BTO segment span",at,"Segment starts, gaps or overruns disagree with real indices");
                    covered+=span;p.segments.push_back(seg);
                }
                if(covered!=s.indices.size())fail("malformed_input","BTO segment coverage",at,"Segments do not cover the index buffer");
                end(g,i);bind(p,s.shader,s.alpha);
                if(toggle) {
                    roles[i]=HeldMesh;
                    result.omitted_parts.push_back({i,std::move(p.name),p.ancestors,blocks[i].offset,s.vertices.size(),s.indices.size()/3,*toggle});
                } else {
                    p.vertices=std::move(s.vertices);p.indices=std::move(s.indices);result.parts.push_back(std::move(p));
                }
                out.shapes.pop_back();
            }
        }
        result.blocks=Json::array();
        for(size_t i=0;i<blocks.size();++i) {
            if(roles[i]==Unseen)fail("unsupported_feature","BTO block closure",blocks[i].offset,"Unqualified block outside the admitted BTO hierarchy");
            constexpr std::string_view status[]={"","parsed_hierarchy","parsed_bound","full_mesh_stream","parsed_binding","omitted_conditional_mesh","parsed_toggle_ref"};
            constexpr std::string_view why[]={"","parent transforms and actual child refs","cull bounds metadata only","complete XYZ/UV and original triangle order","authored references only, no shader or atlas evaluation",
                "exact ToggleRefID attachment with unresolved runtime state; no geometry published","authored integer attachment only, no live record lookup"};
            const auto& b=blocks[i];result.blocks.push_back(Json::Object{{"block_index",i},{"type",b.type},{"source_offset",b.offset},{"bytes",b.size},
                {"status",status[roles[i]]},{"reason",why[roles[i]]}});
        }
        result.ignored_vertex_colors=std::move(object_lod_ignored_vertex_colors);
        return result;
    }
    Json skyrim_object_lod_partial(std::string_view game) {
        if(file.bytes.size()>16u*1024*1024)fail("resource_limit","Skyrim BTO",0,"Skyrim object input exceeds 16 MiB");
        read_table();
        // Generated tiles use bound groups with per-shape atlases. Preserve the
        // stock path's authored normals and triangle filtering for unmarked BTOs.
        if(lodgen_export)return skyrim_object_lod_degraded(game);
        if(file.bytes.size()>8*1024*1024)fail("resource_limit","Skyrim BTO",0,"Preview input exceeds 8 MiB");
        if(roots.size()!=1||blocks.size()>512)fail("unsupported_feature","Skyrim BTO table",0,"Preview requires one root and at most 512 blocks");
        Json::Array parts, omitted, bindings;
        std::vector<bool> visited(blocks.size());
        std::map<uint32_t,std::string> keys;
        size_t triangle_total=0;
        auto reader=[&](uint32_t i,std::string_view type) {
            if(i>=blocks.size()||blocks[i].type!=type)fail("unsupported_feature","Skyrim BTO binding",0,"Unexpected object LOD binding type");
            const auto& b=blocks[i];return Reader(std::span(file.bytes).subspan(b.offset,b.size),b.type);
        };
        std::function<void(uint32_t,const Mat4&,unsigned)> visit=[&](uint32_t i,const Mat4& parent,unsigned depth) {
          if(i==no_ref)return;
          if(i>=blocks.size()||depth>12||visited[i])fail("malformed_input","Skyrim BTO graph",0,"Invalid, cyclic or aliased AV hierarchy");
          visited[i]=true;
          const auto& b=blocks[i];auto r=reader(i,b.type);std::vector<uint32_t> children;
          const auto before=out.shapes.size();
          try {
            if(b.type!="NiNode"&&b.type!="BSMultiBoundNode"&&b.type!="BSOrderedNode"&&b.type!="BSSubIndexTriShape")
                fail("unsupported_feature","Skyrim BTO branch",b.offset,"Unknown static AV block type");
            auto j=av(r,b,objects[i],i);
            if(j["controller"]!=Json(no_ref))fail("unsupported_feature","Skyrim BTO controller",b.offset,"Active transform controller");
            if(objects[i].hidden){omitted.push_back(Json::Object{{"block_index",i},{"code","authored_hidden"}});return;}
            const auto m=multiply(parent,objects[i].local);
            for(float v:m.m)if(!std::isfinite(v))fail("malformed_input","Skyrim BTO transform",b.offset,"Nonfinite composed transform");
            if(b.type!="BSSubIndexTriShape") {
                const auto n=r.u32();count(r,n,4,"Skyrim BTO preview children",128);
                for(uint32_t k=0;k<n;++k)children.push_back(ref(r,b.offset,"Skyrim BTO child"));
                for(auto child:children)visit(child,m,depth+1);
                return;
            }
            auto probe=r;probe.skip(16);
            if(probe.u32()!=no_ref)fail("unsupported_feature","Skyrim BTO skin",b.offset,"Skinned LOD is not projected");
            probe.skip(8);const auto desc=probe.u64();
            if(desc!=0x0001b00000650407ULL&&desc!=0x0003b00007650408ULL)
                fail("unsupported_feature","Skyrim BTO descriptor",b.offset,"Expected authored BS100 28/32-byte atlas shape");
            shape(r,b,objects[i],i,std::move(j),false,false,false,true);
            const auto& s=out.shapes.back();
            auto sh=reader(s.shader,"BSLightingShaderProperty");
            const auto subtype=sh.u32();
            if(subtype!=0)fail("unsupported_feature","Skyrim BTO shader subtype",b.offset,"Only embedded diffuse preview is supported");
            Object so;auto sj=net(sh,blocks[s.shader].offset,so,s.shader);
            if(sj["controller"]!=Json(no_ref)||!so.name.empty())fail("unsupported_feature","Skyrim BTO shader binding",b.offset,"Dynamic or external material");
            sh.skip(8);const Vec2 uv_off{finite(sh),finite(sh)},uv_scale{finite(sh),finite(sh)};
            const auto tx=ref(sh,blocks[s.shader].offset,"Skyrim BTO texture set");
            if(!keys.contains(tx)) {
                auto tr=reader(tx,"BSShaderTextureSet");auto scratch=Json::object();std::array<std::string,9> slots;
                classic_texture_set(tr,blocks[tx],tx,scratch,&slots);
                auto key=normalize_logical_path(slots[0]);if(key.starts_with("data/"))key.erase(0,5);
                if(!key.starts_with("textures/")||!key.ends_with(".dds"))fail("unsupported_feature","Skyrim BTO slot 0",b.offset,"Missing authored diffuse DDS");
                keys.emplace(tx,key);
                bindings.push_back(Json::Object{{"texture_set_block",tx},{"texture_keys",Json::Array{key}}});
            }
            Json::Array pos,uv,ix,normals;
            size_t dropped=0;
            for(size_t k=0;k<s.indices.size();k+=3) {
                const auto a=s.indices[k], c=s.indices[k+1], d=s.indices[k+2];
                if(a>=s.vertices.size()||c>=s.vertices.size()||d>=s.vertices.size()||a==c||a==d||c==d) {++dropped;continue;}
                const auto& p=s.vertices[a].position;const auto& q=s.vertices[c].position;const auto& t=s.vertices[d].position;
                const double x=q.x-p.x,y=q.y-p.y,z=q.z-p.z, u=t.x-p.x,v=t.y-p.y,w=t.z-p.z;
                if(y*w-z*v==0&&z*u-x*w==0&&x*v-y*u==0) {++dropped;continue;}
                ix.push_back(a);ix.push_back(c);ix.push_back(d);
            }
            if(ix.empty())fail("malformed_input","Skyrim BTO triangles",b.offset,"No valid triangles remain");
            if(parts.size()>=96||triangle_total+ix.size()/3>150000)fail("resource_limit","Skyrim BTO preview geometry",b.offset,"Tile publication budget exceeded");
            triangle_total+=ix.size()/3;
            for(const auto& v:s.vertices){pos.push_back(vector_json(v.position));uv.push_back(uv_json({v.uv.x*uv_scale.x+uv_off.x,v.uv.y*uv_scale.y+uv_off.y}));}
            // Both admitted BS100 descriptors store normal.xyz as three bytes at
            // offset 20. Tangents are not needed for this diffuse projection.
            const auto stride=unsigned(desc&15)*4;
            const auto vertex_at=b.offset+probe.offset()+8;
            for(size_t k=0;k<s.vertices.size();++k){
                const auto* n=file.bytes.data()+vertex_at+k*stride+20;
                const auto lane=[](uint8_t v){return float(v)*(2.f/255.f)-1.f;};
                Vec3 normal{lane(n[0]),lane(n[1]),lane(n[2])};
                const auto length=normal.x*normal.x+normal.y*normal.y+normal.z*normal.z;
                if(length<.5f||length>1.5f){normals.clear();break;}
                normals.push_back(vector_json(normal));
            }
            parts.push_back(Json::Object{{"block_index",i},{"name",s.name},{"texture_set_block",tx},
                {"source_local_matrix_row_major",matrix_json(s.local)},{"source_world_matrix_row_major",matrix_json(m)},
                {"positions",std::move(pos)},{"uvs",std::move(uv)},{"normals",std::move(normals)},{"vertex_count",s.vertices.size()},{"triangle_count",ix.size()/3},
                {"indices",std::move(ix)},{"dropped_triangles",dropped}});
          }catch(const Error& e){omitted.push_back(Json::Object{{"block_index",i},{"code",e.code()},{"detail",e.what()}});}
          out.shapes.resize(before);
        };
        visit(roots.front(),identity_matrix(),0);
        return Json::Object{{"schema","bgs-scene-skyrim-object-lod-partial/v1"},{"game",game},{"bs_version",100},
            {"scope","Static authored atlas and geometry preview; collision, effects, DOLRED, shader variants and segment draw rules not evaluated"},
            {"parts",std::move(parts)},{"texture_sets",std::move(bindings)},{"omitted_parts",std::move(omitted)}};
    }
    Json skyrim_object_lod_degraded(std::string_view game) {
        // Structural reading of one object-LOD tile for generator output (the DynDOLOD /
        // xLODGen "LODGen" family). The published projection is still XYZ/UV geometry with
        // one authored diffuse/normal binding per shape, so the hierarchy is walked shape by
        // shape instead of pinning the stock tile contract: extra vertex lanes, shader
        // variants, effect shaders, passthru shapes and unreferenced blocks become recorded
        // degradations rather than a refusal for the whole tile.
        // The partial entry has already validated the input budget and read the table.
        if(roots.size()!=1)fail("unsupported_feature","Skyrim BTO table",0,"Expected one ungrouped root");
        if(blocks.size()>512)fail("resource_limit","Skyrim BTO table",0,"Object LOD block list exceeds 512 blocks");
        auto degradations=Json::array();
        size_t degradation_count=0;
        auto degrade=[&](std::string_view kind,uint32_t block,std::string_view detail) {
            ++degradation_count;
            degradations.push_back(Json::Object{{"kind",std::string(kind)},{"block_index",block},
                {"source_offset",block<blocks.size()?blocks[block].offset:0},{"detail",std::string(detail)}});
        };
        auto hex64=[](uint64_t v) {std::ostringstream s;s<<std::hex<<std::setw(16)<<std::setfill('0')<<v;return s.str();};
        std::vector<bool> seen(blocks.size());
        std::map<uint32_t,std::array<std::string,9>> texture_slots;
        auto claim=[&](uint32_t i,std::string_view kind) {
            if(i==no_ref||i>=blocks.size())fail("malformed_input","Skyrim BTO reference",0,"Missing object LOD reference");
            if(blocks[i].type!=kind)fail("unsupported_feature","Skyrim BTO block type",blocks[i].offset,"Unexpected object LOD binding type");
            if(seen[i])fail("malformed_input","Skyrim BTO reference",blocks[i].offset,"Duplicate or cyclic ownership link");
            seen[i]=true;
            return Reader(std::span(file.bytes).subspan(blocks[i].offset,blocks[i].size),blocks[i].type);
        };
        auto plain_av=[&](Reader& r,uint32_t i) {
            auto j=av(r,blocks[i],objects[i],i);
            if(j["flags"]!=Json(14u)||j["extra_data_refs"]!=Json::array()||j["controller"]!=Json(no_ref)||j["collision"]!=Json(no_ref))
                degrade("av_dependencies",i,"Node carries flags, extra data, a controller or collision this projection does not interpret");
            return j;
        };
        const auto root=roots.front();
        if(blocks[root].type!="NiNode")fail("unsupported_feature","Skyrim BTO root",blocks[root].offset,"Object LOD root is not a NiNode");
        auto rr=claim(root,"NiNode");const auto root_av=plain_av(rr,root);
        const auto n=rr.u32();
        if(n>64)fail("resource_limit","Skyrim BTO children",blocks[root].offset+rr.offset()-4,"Object LOD root carries more than 64 bound groups");
        std::vector<uint32_t> parents;for(uint32_t i=0;i<n;++i)parents.push_back(ref(rr,blocks[root].offset,"Skyrim BTO child"));
        if(rr.remaining()>=4&&rr.u32())degrade("root_effects",root,"Root data carries an active effect reference");
        if(rr.remaining())degrade("root_tail_bytes",root,"Uninterpreted bytes after the root children list");
        auto parts=Json::array();
        for(auto parent:parents){
            auto p=claim(parent,"BSMultiBoundNode");
            {auto pr=p;if(pr.u32()!=no_ref)degrade("bound_name",parent,"Bound node carries a name");}
            plain_av(p,parent);
            const auto shapes=p.u32();
            if(!shapes){degrade("empty_bound",parent,"Bound node carries no shape");continue;}
            if(shapes>8)degrade("bound_shape_count",parent,"Bound node carries more than eight shapes; only the first is published");
            std::vector<uint32_t> shape_refs;for(uint32_t k=0;k<shapes;++k)shape_refs.push_back(ref(p,blocks[parent].offset,"Skyrim BTO mesh"));
            if(p.remaining()>=4&&p.u32())degrade("bound_effects",parent,"Bound node carries an active effect reference");
            const auto bound=ref(p,blocks[parent].offset,"Skyrim BTO bound");
            if(p.remaining()>=4&&p.u32()!=1)degrade("bound_mode",parent,"Bound mode is not the stock per-shape mode");
            if(p.remaining())degrade("bound_tail_bytes",parent,"Uninterpreted bytes after the bound node header");
            for(size_t extra=1;extra<shape_refs.size();++extra){
                const auto skipped=shape_refs[extra];
                if(skipped<blocks.size())seen[skipped]=true;
                degrade("bound_extra_shape",skipped,"Bound node carries more than one shape; only the first is published");
            }
            if(bound!=no_ref&&bound<blocks.size()&&blocks[bound].type=="BSMultiBound"){
                auto br=claim(bound,"BSMultiBound");
                const auto box_id=ref(br,blocks[bound].offset,"Skyrim BTO AABB");
                if(br.remaining())degrade("bound_extent_tail",bound,"Uninterpreted bytes after the bound extent");
                if(box_id!=no_ref&&box_id<blocks.size()&&blocks[box_id].type=="BSMultiBoundAABB"){
                    auto box=claim(box_id,"BSMultiBoundAABB");auto aabb=Json::array();
                    for(unsigned k=0;k<6&&box.remaining()>=4;++k)aabb.push_back(finite(box));
                    if(box.remaining())degrade("aabb_tail_bytes",box_id,"Uninterpreted bytes after the six extent floats");
                }else degrade("bound_extent_missing",bound,"Bound node does not carry the expected AABB extent");
            }else degrade("bound_extent_missing",parent,"Bound node does not carry a bound extent");
            const auto i=shape_refs.front();
            auto mesh=claim(i,"BSSubIndexTriShape");
            auto av_j=plain_av(mesh,i);const std::string name=objects[i].name;
            uint64_t desc=0;uint32_t stride=0;
            {auto probe=mesh;probe.skip(16);const auto skin=probe.u32();const auto shader_ref=probe.u32();const auto alpha=probe.u32();
             if(skin!=no_ref)degrade("skin_dependency",i,"Shape is skinned");
             if(alpha!=no_ref)degrade("alpha_property",i,"Shape carries an alpha property");
             desc=probe.u64();stride=uint32_t(desc&15)*4;
             if(!((desc>>44)&1))fail("unsupported_feature","Skyrim BTO descriptor",blocks[i].offset+probe.offset()-8,"Shape declares no vertex position");
             if(!((desc>>44)&2))degrade("vertex_lane:uv",i,"Shape declares no UV channel; published UVs stay zero");
             if((desc>>44)&~(uint64_t)(1|2|8|16|32|1024))degrade("vertex_lane_flags",i,"Descriptor declares unqualified attribute flags");
             if(stride!=28&&stride!=32)degrade("vertex_stride",i,"Descriptor stride is neither the authored 28-byte nor 32-byte layout");
             if((desc>>44)&32)degrade("vertex_lane:colour",i,"Authored colour lane is dropped");
             if(((desc>>44)&~32ULL&1024ULL)==0&&((desc>>44)&(8|16))==(8|16))degrade("packed_shading_frame",i,"Packed normal/tangent lanes are dropped; only XYZ/UV is published");
             (void)shader_ref;}
            if(name.find("passthru")!=std::string::npos){
                degrade("passthru_shape",i,"Tree/object passthru shape is not published");
                continue;
            }
            shape(mesh,blocks[i],objects[i],i,std::move(av_j));auto& s=out.shapes;
            Shape& shp=s.back();
            auto pos=Json::array(),uv=Json::array(),ix=Json::array();
            for(const auto& v:shp.vertices){pos.push_back(vector_json(v.position));uv.push_back(uv_json(v.uv));}
            for(auto k:shp.indices)ix.push_back(k);
            const size_t triangles=shp.indices.size()/3;
            auto segments=Json::array();
            if(mesh.remaining()<4)degrade("segments_missing",i,"Shape carries no segment table");
            else{
                const auto rows=mesh.u32();
                if(rows>16)degrade("segment_rows",i,"Segment table carries more rows than the authored large-reference layout");
                if(mesh.remaining()!=size_t(rows)*9)degrade("segments_extent",i,"Segment table size does not match its row count");
                else{
                    size_t covered=0;
                    for(uint32_t k=0;k<rows;++k){
                        const auto row_at=blocks[i].offset+mesh.offset();
                        const auto flag=mesh.u8();const auto start=mesh.u32();const auto count_tri=mesh.u32();
                        if(flag)degrade("segment_flags",i,"Segment row declares non-stock flags");
                        if(count_tri&&start!=3*covered)degrade("segment_coverage",i,"Segment rows are not contiguous over the stored triangles");
                        if(count_tri>triangles-covered){degrade("segment_overflow",i,"Segment row exceeds the stored triangles");break;}
                        covered+=count_tri;
                        segments.push_back(Json::Object{{"flags",uint32_t(flag)},{"start_index",start},{"triangle_count",count_tri},{"source_offset",row_at}});
                    }
                    if(covered!=triangles)degrade("segment_coverage",i,"Segment rows do not cover all stored triangles");
                }
            }
            if(shp.shader==no_ref||shp.shader>=blocks.size()||blocks[shp.shader].type!="BSLightingShaderProperty"){
                degrade("effect_shader",i,"Shape material is not a lighting shader; geometry is not published");
                s.pop_back();
                continue;
            }
            auto sh=claim(shp.shader,"BSLightingShaderProperty");
            const auto subtype=sh.u32();
            {auto pr=sh;if(pr.u32()!=no_ref)degrade("material_name",shp.shader,"Lighting shader carries a name");}
            Object so;auto dep=net(sh,blocks[shp.shader].offset,so,shp.shader);
            if(dep["extra_data_refs"]!=Json::array()||dep["controller"]!=Json(no_ref))degrade("shader_dependencies",shp.shader,"Shader carries extra data or a controller");
            const auto f1=sh.u32(),f2=sh.u32();
            const Vec2 uv_off{finite(sh),finite(sh)},uv_scale{finite(sh),finite(sh)};
            const auto texture_set=ref(sh,blocks[shp.shader].offset,"Skyrim BTO atlas");
            if(subtype!=0)degrade("shader_subtype",shp.shader,"Lighting shader subtype is not the stock opaque subtype");
            if(uv_off.x!=0||uv_off.y!=0||uv_scale.x!=1||uv_scale.y!=1)degrade("shader_uv_transform",shp.shader,"Authored UV transform is not applied");
            if(sh.remaining())degrade("shader_tail_bytes",shp.shader,"Uninterpreted shader tail bytes (material execution is not evaluated)");
            Json keys=Json::array();
            std::array<std::string,9> slots{};
            if(texture_set!=no_ref&&texture_set<blocks.size()&&blocks[texture_set].type=="BSShaderTextureSet"){
                const auto cached=texture_slots.find(texture_set);
                if(cached!=texture_slots.end()) slots=cached->second;
                else{
                    auto ts=claim(texture_set,"BSShaderTextureSet");
                    auto entry=Json::object();
                    classic_texture_set(ts,blocks[texture_set],texture_set,entry,&slots);
                    if(ts.remaining())degrade("texture_set_tail_bytes",texture_set,"Uninterpreted bytes after the nine texture slots");
                    texture_slots.emplace(texture_set,slots);
                }
            }else degrade("atlas_missing",shp.shader,"Lighting shader does not carry a texture set");
            for(size_t k=0;k<slots.size();++k){
                if(slots[k].empty()){
                    if(k==0)degrade("atlas_key",texture_set,"Diffuse slot is empty");
                    keys.push_back(nullptr);
                    continue;
                }
                auto key=normalize_logical_path(slots[k]);if(key.starts_with("data/"))key.erase(0,5);
                if(k<2){
                    if(!key.ends_with(".dds")||key.find("textures/")!=0)
                        degrade("atlas_key",texture_set,"Authored slot is not a Data-relative .dds key");
                    keys.push_back(Json(key));
                }else{
                    if(!slots[k].empty())degrade("atlas_extra_slot:"+std::to_string(k),texture_set,"Author texture slot beyond diffuse/normal is not published");
                    keys.push_back(nullptr);
                }
            }
            parts.push_back(Json::Object{{"block_index",i},{"name",name},{"ancestors",Json::Array{root,parent}},
                {"shape_type","BSSubIndexTriShape"},{"source_local_matrix_row_major",matrix_json(shp.local)},
                {"source_world_matrix_row_major",matrix_json(multiply(multiply(objects[root].local,objects[parent].local),shp.local))},
                {"positions",std::move(pos)},{"uvs",std::move(uv)},{"indices",std::move(ix)},
                {"vertex_count",shp.vertices.size()},{"triangle_count",triangles},
                {"vertex_descriptor",hex64(desc)},{"vertex_stride",stride},
                {"shader_subtype",subtype},{"shader_block",shp.shader},{"texture_set_block",texture_set},
                {"shader_flags",Json::Array{f1,f2}},{"texture_keys",std::move(keys)},{"segments",std::move(segments)}});
            s.pop_back();
        }
        auto ignored=Json::array();
        for(size_t i=0;i<blocks.size();++i)if(!seen[i])
            ignored.push_back(Json::Object{{"block_index",i},{"type",blocks[i].type},{"source_offset",blocks[i].offset},{"bytes",blocks[i].size}});
        const bool complete=degradation_count==0;
        return Json::Object{{"schema","bgs-scene-skyrim-object-lod-degraded/v1"},{"game",std::string(game)},{"bs_version",100},
            {"root_block",root},{"parts",std::move(parts)},{"ignored_blocks",std::move(ignored)},{"degradations",std::move(degradations)},
            {"complete",complete},
            {"scope","Structural object LOD projection for generator output: published shapes are authored XYZ/UV geometry with their own diffuse/normal keys at the compiled source placement; dropped vertex lanes, material variants, effect shaders, passthru shapes and unreferenced blocks are listed under degradations. No shader execution, atlas content, visibility or REFR claim"}};
    }
    Json skyrim_object_lod(std::string_view game,bool diagnostic_geometry=false) {
        constexpr uint32_t diagnostic_flags=0x2080000Eu, ordinary_flags=14u;
        // Dedicated BS100 qualification; the sibling BS130 scanner and its
        // partial-publication rules are not used for Skyrim assets.
        if(file.bytes.size()>1024*1024)fail("resource_limit","Skyrim BTO",0,"Skyrim object input exceeds 1 MiB");
        read_table();
        if(roots.size()!=1||out.metadata["groups"]!=Json::array()||blocks.size()>32)
            fail("unsupported_feature","Skyrim BTO table",0,"Expected one ungrouped root and at most 32 blocks");
        std::vector<bool> seen(blocks.size());
        auto claim=[&](uint32_t i,std::string_view kind) {
            if(i==no_ref||i>=blocks.size())fail("malformed_input","Skyrim BTO reference",0,"Missing required object LOD reference");
            const auto& b=blocks[i];
            if(b.type!=kind)fail("unsupported_feature","Skyrim BTO block type",b.offset,"Unexpected object LOD binding type");
            if(seen[i])fail("malformed_input","Skyrim BTO reference",b.offset,"Duplicate or cyclic ownership link");
            seen[i]=true;
            return Reader(std::span(file.bytes).subspan(b.offset,b.size),b.type);
        };
        auto end=[&](const Reader& r,uint32_t i){if(r.remaining())fail("unsupported_feature","Skyrim BTO block tail",blocks[i].offset+r.offset(),"Uninterpreted bytes after qualified fields");};
        auto object_av=[&](Reader& r,uint32_t i,std::vector<uint32_t>* extra=nullptr) {
            auto j=av(r,blocks[i],objects[i],i,extra);
            const bool diagnostic_shape=diagnostic_geometry&&blocks[i].type=="BSSubIndexTriShape";
            const auto required_flags=diagnostic_shape?diagnostic_flags:ordinary_flags;
            const bool one_candidate=!diagnostic_shape&&extra&&extra->size()==1;
            if(j["flags"]!=Json(required_flags)||(!one_candidate&&j["extra_data_refs"]!=Json::array())||j["controller"]!=Json(no_ref)||j["collision"]!=Json(no_ref))
                fail("unsupported_feature","Skyrim BTO AV dependencies",blocks[i].offset,"Requires stock flags and no active dependencies");
            return j;
        };
        const auto root=roots.front();auto rr=claim(root,"NiNode");object_av(rr,root);
        const auto n=rr.u32();count(rr,n,4,"Skyrim BTO children",3);
        const bool mixed=n==3;
        if(diagnostic_geometry&&n!=1)
            fail("unsupported_feature","Skyrim BTO geometry diagnostic root",blocks[root].offset,"Geometry diagnostic requires exactly one ordinary branch");
        if(!n||objects[root].name!="Obj"||(mixed&&blocks.size()!=20))
            fail("unsupported_feature","Skyrim BTO root",blocks[root].offset,"Unqualified Obj hierarchy");
        std::vector<uint32_t> parents;for(uint32_t i=0;i<n;++i)parents.push_back(ref(rr,blocks[root].offset,"Skyrim BTO child"));
        if(rr.u32()!=0)fail("unsupported_feature","Skyrim BTO root effects",blocks[root].offset+rr.offset()-4,"Active effects not covered");
        end(rr,root);
        uint32_t atlas_ref=no_ref,mountain_ref=no_ref;auto atlas_slots=Json::array(),atlas_keys=Json::array();
        auto mountain_slots=Json::array(),mountain_keys=Json::array();
        auto parts=Json::array();std::vector<std::string> roles;bool segmented_large_ref=false;
        for(auto parent:parents){
            auto p=claim(parent,"BSMultiBoundNode");{auto pr=p;if(pr.u32()!=no_ref)fail("unsupported_feature","Skyrim BTO bound name",blocks[parent].offset,"Expected unnamed bound node");}
            object_av(p,parent);
            if(p.u32()!=1)fail("unsupported_feature","Skyrim BTO bound children",blocks[parent].offset+p.offset()-4,"Expected one shape per bound node");
            const auto i=ref(p,blocks[parent].offset,"Skyrim BTO mesh");
            if(p.u32()!=0)fail("unsupported_feature","Skyrim BTO node effects",blocks[parent].offset+p.offset()-4,"Active effects not covered");
            const auto bound=ref(p,blocks[parent].offset,"Skyrim BTO bound");
            if(p.u32()!=1)fail("unsupported_feature","Skyrim BTO bound mode",blocks[parent].offset+p.offset()-4,"Unknown bound mode");
            end(p,parent);
            auto br=claim(bound,"BSMultiBound");const auto box_id=ref(br,blocks[bound].offset,"Skyrim BTO AABB");end(br,bound);
            auto box=claim(box_id,"BSMultiBoundAABB");auto aabb=Json::array();
            for(unsigned k=0;k<6;++k){const float x=finite(box);if(k>=3&&x<0)fail("malformed_input","Skyrim BTO AABB",blocks[box_id].offset+box.offset()-4,"Negative extent");aabb.push_back(x);}
            end(box,box_id);
            auto mesh=claim(i,"BSSubIndexTriShape");std::vector<uint32_t> extra_refs;
            auto av_j=object_av(mesh,i,(n==1||mixed)?&extra_refs:nullptr);const auto& name=objects[i].name;
            // Diagnostic admission requires an empty extras list: name, count and controller precede the raw word.
            const auto flags_at=blocks[i].offset+12;
            const auto raw_av_flags=diagnostic_geometry?av_j["flags"]:Json();
            const auto ordinal=roles.size();const bool large=!extra_refs.empty();
            // Three children are only admissible as the observed ordered triple:
            // plain 28B, marked 28B, marked 32B. Names do not replace attachment checks.
            if(mixed){
                constexpr std::array<std::string_view,3> expected={"Obj","obj-LargeRef","objHD-LargeRef"};
                if(name!=expected[ordinal]||large!=(ordinal!=0))
                    fail("unsupported_feature","Skyrim BTO mixed shape role",blocks[i].offset,"Unqualified ordered role or DOLRED attachment");
            }
            const bool hd=mixed?ordinal==2:large;
            const bool segmented=mixed||large;
            Json annotation=nullptr;
            if(large){
                if(!mixed&&name!="objsnowHD-LargeRef")fail("unsupported_feature","Skyrim BTO AV dependencies",blocks[i].offset,"Unqualified annotated shape role");
                const auto x=extra_refs.front();auto ex=claim(x,"BSDistantObjectLargeRefExtraData");
                if(ex.remaining()!=5||this->name(ex,blocks[x].offset)!="DOLRED"||ex.u8()!=1)
                    fail("unsupported_feature","Skyrim BTO DOLRED",blocks[x].offset,"Expected exact DOLRED name and observed true Boolean");
                end(ex,x);segmented_large_ref=true;
                annotation=Json::Object{{"block_index",x},{"source_offset",blocks[x].offset},{"raw_value_u8",1},{"value",true}};
            }
            if((!large&&name!="Obj"&&name!="objsnow")||std::find(roles.begin(),roles.end(),name)!=roles.end())
                fail("unsupported_feature","Skyrim BTO mesh role",blocks[i].offset,"Unknown or repeated object shape role");
            roles.push_back(name);
            // Shape validates the BS100 descriptor offsets and f32/half streams.
            // The exact descriptor gate keeps unknown packed channels out of this slice.
            {auto probe=mesh;probe.skip(16);const auto skin=probe.u32();probe.u32();const auto alpha=probe.u32();
             if(skin!=no_ref||alpha!=no_ref)fail("unsupported_feature","Skyrim BTO mesh dependencies",blocks[i].offset+probe.offset()-12,"Skin or alpha not covered");
             if(probe.u64()!=(hd?0x0003b00007650408ULL:0x0001b00000650407ULL))
                 fail("unsupported_feature","Skyrim BTO descriptor",blocks[i].offset+probe.offset()-8,"Expected the qualified BS100 descriptor for this shape family");}
            shape(mesh,blocks[i],objects[i],i,std::move(av_j));auto& s=out.shapes.back();
            const auto seg=blocks[i].offset+mesh.offset();
            // Only the explicit geometry diagnostic may admit the exact empty-first pair.
            const bool dual=diagnostic_geometry&&!segmented&&mesh.remaining()==4+9*2;
            const uint32_t row_count=segmented?16:dual?2:1;
            if(mesh.remaining()!=4+9*row_count||mesh.u32()!=row_count)
                fail("unsupported_feature","Skyrim BTO segment extent",seg,"Unexpected segment count or unqualified trailing bytes");
            auto segments=Json::array();const auto triangles=s.indices.size()/3;size_t covered=0;
            for(uint32_t k=0;k<row_count;++k){
                const auto row_at=blocks[i].offset+mesh.offset();const auto flag=mesh.u8();const auto start=mesh.u32(),count=mesh.u32();
                if(flag!=0||(!segmented&&start!=0))fail("unsupported_feature","Skyrim BTO segment flags/start",row_at,"Unqualified flags or ordinary segment start");
                if(dual&&(k==0?count!=0:count==0||count!=triangles))
                    fail("malformed_input","Skyrim BTO segment coverage",row_at+5,"Geometry diagnostic pair requires an empty first and complete nonempty second segment");
                // BS100 nonempty starts index the scalar u16 stream, not triangle ordinals.
                if((count?start!=3*covered:start!=0)||count>triangles-covered)
                    fail("malformed_input","Skyrim BTO segment coverage",row_at+1,"Segment start/count overlaps, skips, or exceeds stored triangles");
                covered+=count;
                auto row=Json::Object{{"flags",uint32_t(flag)},{"start_index",start},{"triangle_count",count}};
                if(dual)row["source_offset"]=row_at;
                segments.push_back(std::move(row));
            }
            if(covered!=triangles)fail("malformed_input","Skyrim BTO segment coverage",seg,"Segments do not cover all stored triangles");
            end(mesh,i);
            auto sh=claim(s.shader,"BSLightingShaderProperty");
            if(sh.u32()!=0)fail("unsupported_feature","Skyrim BTO lighting subtype",blocks[s.shader].offset,"Only subtype 0 is qualified");
            {auto pr=sh;if(pr.u32()!=no_ref)fail("unsupported_feature","Skyrim BTO material name",blocks[s.shader].offset+4,"Expected an embedded atlas binding");}
            Object so;auto dep=net(sh,blocks[s.shader].offset,so,s.shader);
            if(dep["extra_data_refs"]!=Json::array()||dep["controller"]!=Json(no_ref))fail("unsupported_feature","Skyrim BTO shader dependencies",blocks[s.shader].offset,"Active shader dependencies not covered");
            const auto f1=sh.u32(),f2=sh.u32();const Vec2 uv_off{finite(sh),finite(sh)},uv_scale{finite(sh),finite(sh)};
            const auto tx=ref(sh,blocks[s.shader].offset,"Skyrim BTO atlas");
            constexpr std::string_view tail="0000000000000000000000000000803f000000000000803f000000000000803f0000803f0000803f0000803f0000803f0000000000000000";
            constexpr std::string_view annotated_tail="0000000000000000000000000000803f030000000000803f000000000000803f0000803f0000803f0000803f0000803f0000000000000000";
            if(f1!=0x80400000u||f2!=(hd?0x80000021u:5u)||uv_off.x!=0||uv_off.y!=0||uv_scale.x!=1||uv_scale.y!=1||sh.remaining()!=56||hex(sh.bytes(56))!=(hd?annotated_tail:tail))
                fail("unsupported_feature","Skyrim BTO shader layout",blocks[s.shader].offset,"Unqualified shader flags, UV transform, or tail");
            end(sh,s.shader);
            // Plain + marked 28B must share their actual atlas block. The mixed
            // HD part must own its distinct mountain texture set. claim rejects aliasing.
            auto& binding_ref=mixed&&hd?mountain_ref:atlas_ref;
            auto& binding_slots=mixed&&hd?mountain_slots:atlas_slots;
            auto& binding_keys=mixed&&hd?mountain_keys:atlas_keys;
            if(binding_ref==no_ref){
                auto ar=claim(tx,"BSShaderTextureSet");auto unused=Json::object();std::array<std::string,9> slots;
                classic_texture_set(ar,blocks[tx],tx,unused,&slots);end(ar,tx);
                for(size_t k=0;k<slots.size();++k){
                    binding_slots.push_back(slots[k]);
                    if(k<2){
                        auto key=normalize_logical_path(slots[k]);if(key.starts_with("data/"))key.erase(0,5);
                        const bool qualified=hd?key.starts_with("textures/landscape/mountains/"):
                            key.starts_with("textures/terrain/")&&key.find("/objects/")!=std::string::npos;
                        if(!qualified||!key.ends_with(".dds"))
                            fail("unsupported_feature","Skyrim BTO atlas key",blocks[tx].offset,"Unqualified paired DDS namespace");
                        if(hd&&k==1){auto diffuse=normalize_logical_path(slots[0]);if(diffuse.starts_with("data/"))diffuse.erase(0,5);
                            if(key!=diffuse.substr(0,diffuse.size()-4)+"_n.dds")
                                fail("unsupported_feature","Skyrim BTO atlas key",blocks[tx].offset,"Expected authored diffuse and matching normal paths");}
                        binding_keys.push_back(key);
                    }else{
                        if(!slots[k].empty())fail("unsupported_feature","Skyrim BTO atlas slots",blocks[tx].offset,"Only diffuse and normal slot metadata are qualified");
                        binding_keys.push_back(nullptr);
                    }
                }
                binding_ref=tx;
            }else if(tx!=binding_ref)fail("unsupported_feature","Skyrim BTO atlas sharing",blocks[s.shader].offset,"Object branches must share the authored atlas block");
            const auto m=multiply(multiply(objects[root].local,objects[parent].local),s.local);
            for(float v:m.m)if(!std::isfinite(v))fail("malformed_input","Skyrim BTO transform",blocks[i].offset,"Nonfinite composed transform");
            auto pos=Json::array(),uv=Json::array(),ix=Json::array();
            for(const auto& v:s.vertices){pos.push_back(vector_json(v.position));uv.push_back(uv_json(v.uv));}
            for(auto k:s.indices)ix.push_back(k);
            if(diagnostic_geometry){
                parts.push_back(Json::Object{{"block_index",i},{"name",name},{"ancestors",Json::Array{root,parent}},{"shape_type","BSSubIndexTriShape"},
                    {"source_local_matrix_row_major",matrix_json(s.local)},{"source_world_matrix_row_major",matrix_json(m)},
                    {"positions",std::move(pos)},{"uvs",std::move(uv)},{"indices",std::move(ix)},{"vertex_count",s.vertices.size()},{"triangle_count",triangles},
                    {"vertex_descriptor","0001b00000650407"},{"vertex_stride",28},{"segments",std::move(segments)},
                    {"av_flags",Json::Object{{"raw_u32",raw_av_flags},{"source_offset",flags_at},{"uninterpreted_mask_u32",diagnostic_flags^ordinary_flags},
                        {"uninterpreted_bits_lsb0",Json::Array{23,29}}}}});
                out.shapes.pop_back();
                continue;
            }
            auto part=Json::Object{{"block_index",i},{"name",name},{"ancestors",Json::Array{root,parent}},{"shape_type","BSSubIndexTriShape"},
                {"source_local_matrix_row_major",matrix_json(s.local)},{"source_world_matrix_row_major",matrix_json(m)},
                {"positions",std::move(pos)},{"uvs",std::move(uv)},{"indices",std::move(ix)},{"vertex_count",s.vertices.size()},{"triangle_count",triangles},
                {"vertex_descriptor",hd?"0003b00007650408":"0001b00000650407"},{"vertex_stride",hd?32:28},{"shader_subtype",0},{"shader_block",s.shader},{"texture_set_block",tx},
                {"shader_flags",Json::Array{f1,f2}},{"bound",Json::Object{{"block_index",bound},{"aabb_block_index",box_id},{"center_extents",std::move(aabb)}}},
                {"segments",std::move(segments)}};
            if(large)part["large_ref_annotation"]=std::move(annotation);
            parts.push_back(std::move(part));
            out.shapes.pop_back();
        }
        auto full=Json::array();for(size_t i=0;i<blocks.size();++i){
            if(!seen[i])fail("unsupported_feature","Skyrim BTO closure",blocks[i].offset,"Unreachable or unqualified block");
            full.push_back(Json::Object{{"block_index",i},{"type",blocks[i].type},{"source_offset",blocks[i].offset},{"bytes",blocks[i].size}});
        }
        if(diagnostic_geometry)return Json::Object{{"schema","bgs-scene-skyrim-classic-object-geometry/v1"},{"game",std::string(game)},
            {"bs_version",100},{"root_block",root},{"parts",std::move(parts)},{"blocks",std::move(full)},
            {"scope","CPU static geometry diagnostic only. AV bits 23 and 29 are uninterpreted; no shadow, material, visibility or CELL claim. Source placement includes tile origin."}};
        if(mixed)return Json::Object{{"schema","bgs-scene-skyrim-object-lod-mixed/v1"},{"game",std::string(game)},{"bs_version",100},{"root_block",root},
            {"parts",std::move(parts)},{"blocks",std::move(full)},{"texture_sets",Json::Array{
                Json::Object{{"texture_set_block",atlas_ref},{"texture_slots",std::move(atlas_slots)},{"texture_keys",std::move(atlas_keys)}},
                Json::Object{{"texture_set_block",mountain_ref},{"texture_slots",std::move(mountain_slots)},{"texture_keys",std::move(mountain_keys)}}}},
            {"scope","Compiled geometry with authored source placement and per-shape texture binding. DOLRED is metadata only; do not add a tile offset or infer rendering, visibility or REFR identity"}};
        return Json::Object{{"schema",segmented_large_ref?"bgs-scene-skyrim-object-lod-segmented-large-ref/v1":"bgs-scene-skyrim-object-lod/v1"},{"game",std::string(game)},{"bs_version",100},{"root_block",root},
            {"parts",std::move(parts)},{"blocks",std::move(full)},{"atlas",Json::Object{{"texture_set_block",atlas_ref},{"texture_slots",std::move(atlas_slots)},{"texture_keys",std::move(atlas_keys)}}},
            {"scope",segmented_large_ref?"Compiled geometry with embedded source placement; do not add a tile offset. DOLRED is shape metadata, not a FormID or visibility decision. Packed vertex channels and material execution are not evaluated":"Compiled geometry with embedded source placement; do not add a tile offset. Original f32 XYZ, widened f16 UV and original u16 triangle order. Packed normal/tangent channels, atlas content, shader behavior and runtime REFRs are not evaluated"}};
    }
    // BS100 FaceGeom can mix bone-local and model-space dynamic positions.
    // NiSkinData rows follow the NiSkinInstance bone list, not block order.
    // Only the head's inverse bind is needed by the static head projection.
    std::optional<Mat4> facegen_head_bind(uint32_t data,size_t bone_count,size_t head) const {
        if(data==no_ref||blocks[data].type!="NiSkinData")return std::nullopt;
        const auto& b=blocks[data];
        Reader r(std::span(file.bytes).subspan(b.offset,b.size),"FaceGen NiSkinData");
        r.skip(52); // global-to-skin, not a per-bone inverse bind
        if(r.u32()!=bone_count)return std::nullopt;
        const auto weighted=r.u8();if(weighted>1)return std::nullopt;
        count(r,bone_count,70,"FaceGen skin bones");
        std::optional<Mat4> result;
        for(size_t k=0;k<bone_count;++k) {
            if(k==head) {
                std::array<float,9> rotation{};for(auto& v:rotation)v=finite(r);
                const Vec3 translation{finite(r),finite(r),finite(r)};
                const float scale=finite(r);if(scale<=0)return std::nullopt;
                result=make_nif_transform(translation,rotation,scale);
                Mat4 inverse;if(!invert_affine(*result,inverse))return std::nullopt;
            } else r.skip(52);
            r.skip(16); // bone-local bounding sphere
            const auto vertices=r.u16();
            if(weighted)r.skip(size_t(vertices)*6); // uint16 index, float weight
        }
        return r.remaining()?std::nullopt:result;
    }
    void graph() {
        std::vector<uint8_t> color(blocks.size());
        std::function<void(uint32_t,size_t)> validate=[&](uint32_t i,size_t depth) {
            if(i==no_ref)return;if(depth>512)fail("resource_limit","node hierarchy",blocks[i].offset,"Hierarchy exceeds depth budget");
            if(color[i]==1)fail("malformed_input","node hierarchy",blocks[i].offset,"NIF hierarchy cycle");
            if(color[i]==2)return;color[i]=1;for(auto c:objects[i].children)validate(c,depth+1);color[i]=2;
        };
        for(uint32_t i=0;i<objects.size();++i)validate(i,0);
        // This first-slice tree mode rejects DAG instancing explicitly instead of
        // picking a parent or silently dropping a second draw. No guessed world.
        std::vector<uint32_t> parents(blocks.size());for(const auto& o:objects)for(auto c:o.children)if(c!=no_ref&&++parents[c]>1)
            fail("unsupported_feature","node DAG",blocks[c].offset,"Multiple parents/duplicate child links require explicit instancing support");
        std::vector<bool> visited(blocks.size());
        std::map<uint32_t,Mat4> bone_world;
        std::function<void(uint32_t,const Mat4&,size_t)> visit=[&](uint32_t i,const Mat4& parent,size_t depth) {
            if(i==no_ref)return;
            // validate() memoizes by block ID, not by footer-root depth. Bound
            // the actual recursive traversal independently of that cache.
            if(depth>512)fail("resource_limit","node hierarchy",blocks[i].offset,"Hierarchy exceeds depth budget");
            if(visited[i])fail("unsupported_feature","footer DAG",blocks[i].offset,"Overlapping footer roots require instancing support");visited[i]=true;
            auto& o=objects[i];if(!o.av){feature(out.unsupported,"Non-AV scene child/root "+std::to_string(i));return;}
            // A hidden AV object is authored as not drawn: skipping it is the source
            // semantics, not a degradation, so the subtree stays out of the draw list
            // and the decision is recorded by block.
            if(o.hidden) {feature(out.unsupported,"hidden_av_object_not_drawn:block "+std::to_string(i));return;}
            auto world=multiply(parent,o.local);if(o.shape)out.instances.push_back({o.shape_index,world});
            if(!dynamic_positions.empty()&&o.node&&o.name=="NPC Head [Head]")bone_world.emplace(i,world);
            for(auto child:o.children)visit(child,world,depth+1);
        };
        for(auto root:roots)visit(root,identity_matrix(),0);
        // FaceGen's main head already carries its bind translation. Other
        // head-local parts often have an identity placement; attach only via
        // the referenced and reachable head bone, never a guessed height.
        for(auto& inst:out.instances) {
            auto& s=out.shapes.at(inst.shape);
            if(!dynamic_positions.contains(s.block))continue;
            const auto skin=objects[s.block].skin_ref;
            const auto root=skin_instances.at(skin)[2];
            const auto& local=objects[s.block].local;
            if(root==no_ref||objects[root].name!="BSFaceGenNiNodeSkinned"||
               local.m[3]!=0 || local.m[7]!=0 || local.m[11]!=0)continue;
            const auto it=skin_bones.find(skin);if(it==skin_bones.end())continue;
            for(size_t k=0;k<it->second.size();++k) {
                const auto bone=it->second[k];const auto found=bone_world.find(bone);
                if(found==bone_world.end())continue;
                inst.world=multiply(found->second,local);
                s.metadata["facegen_bind_bone"]=bone;
                try {
                    const auto bind=facegen_head_bind(skin_instances.at(skin)[0],it->second.size(),k);
                    if(bind) {
                        inst.world=multiply(multiply(found->second,*bind),local);
                        s.metadata["facegen_skin_to_head"]=matrix_json(*bind);
                        break;
                    }
                } catch(const Error&) {
                    // A missing or malformed optional bind must not drop the actor.
                }
                feature(out.unconsumed,"facegen_head_bind_unavailable:block "+std::to_string(s.block));
                break;
            }
        }
        for(const auto& s:out.shapes)if(!visited[s.block])feature(out.unsupported,"Unreachable BSTriShape "+std::to_string(s.block));
        auto root_json=Json::array();for(auto r:roots)root_json.push_back(r);
        out.metadata["roots"]=std::move(root_json);out.metadata["blocks"]=std::move(table);out.metadata["strings"]=std::move(string_table);
        out.metadata["nodes"]=std::move(node_table);out.metadata["shaders"]=std::move(shader_table);out.metadata["block_count"]=blocks.size();
        out.metadata["node_count"]=std::count_if(objects.begin(),objects.end(),[](const auto& o){return o.node;});
        out.metadata["shape_count"]=out.shapes.size();out.metadata["hierarchy_policy"]="T*R*S; parent*local; tree mode; cycles invalid, DAG instancing typed not covered";
    }
};
}
Nif read_nif(const FileData& file,NifDialect dialect,const FileData* skeleton,const Fo4IdlePose* idle) {
    Parser p(file,dialect);p.read_table();p.read_blocks();
    if(!p.pending_skinned_shapes.empty())p.resolve_skinned_shapes(idle!=nullptr);
    if(!p.pending_fo4_skinned_shapes.empty())p.resolve_fo4_skinned_shapes(skeleton,idle);
    if(!p.pending_classic_shapes.empty())p.resolve_classic_shapes();
    p.resolve_inline_materials();
    p.graph();
    if(idle&&p.profile.bs_version==100)p.pose_skyrim(*idle);
    return std::move(p.out);
}
NifTextureDependencies read_nif_texture_dependencies(const FileData& file,NifDialect dialect) {
    Parser p(file,dialect);p.read_table();
    NifTextureDependencies out;
    // Inventory declared bindings, not just the drawable subset. A bad or
    // unsupported geometry, shader tail, or sibling binding must not hide
    // its texture set. Never inspect arbitrary strings or decode triangles.
    for(const auto& b:p.blocks) {
        Reader r(std::span(file.bytes).subspan(b.offset,b.size),b.type);
        try {
            if(b.type=="BSShaderTextureSet") {
                const auto n=r.u32();count(r,n,4,"texture-set slots",32);
                for(uint32_t i=0;i<n;++i) {
                    auto raw=r.sized_string();
                    if(!raw.empty()&&raw.back()=='\0')raw.pop_back();
                    if(!raw.empty())out.textures.push_back(std::move(raw));
                }
            } else if(dialect==NifDialect::Fo4Bs130&&
                      (b.type=="BSLightingShaderProperty"||b.type=="BSEffectShaderProperty")) {
                if(b.type=="BSLightingShaderProperty")r.skip(4); // BS130 shader type before NiObjectNET
                auto raw=p.name(r,b.offset);
                // A NiObjectNET name can also be a label, not a material path.
                auto folded=raw;
                for(char& c:folded)if(c>='A'&&c<='Z')c=char(c-'A'+'a');
                if(folded.ends_with(".bgsm")||folded.ends_with(".bgem"))out.materials.push_back(std::move(raw));
            }
        } catch(const Error& e) {
            if(e.code()=="resource_limit")throw;
            out.skipped.emplace_back(e.code(),e.what(),Json::Object{{"block_type",b.type},{"offset",b.offset}});
        }
    }
    return out;
}
} // namespace bgs::scene::assets

namespace bgs::scene {
namespace {
Json inspect_static_ni_geometry(assets::Parser& p,const FileData& src,uint32_t selected) {
    using namespace assets;
    if(p.blocks.size()>96)throw Error("resource_limit","Static geometry diagnostic exceeds 96 NIF blocks");
    const auto root=p.roots.front();
    auto reader=[&](uint32_t i) {const auto& b=p.blocks[i];return Reader(std::span(src.bytes).subspan(b.offset,b.size),b.type);};
    auto has_controller=[&](Reader r,const Block& b) {
        r.u32();const auto count_extra=r.u32();count(r,count_extra,4,"diagnostic extra refs",16);
        for(uint32_t i=0;i<count_extra;++i)(void)p.ref(r,b.offset,"diagnostic extra ref");
        return p.ref(r,b.offset,"diagnostic controller")!=no_ref;
    };
    auto static_av=[&](Reader r,const Block& b) {
        if(has_controller(r,b))return false;
        r.u32();const auto count_extra=r.u32();r.skip(size_t(count_extra)*4+4);
        return !(r.u32()&1);
    };
    // Discover parentage across the declared child tree before selecting. Ordered
    // and billboard node child lists use the NiNode layout, but their derived
    // behavior remains opaque and any path through them is ineligible.
    const auto n=p.blocks.size();std::vector<bool> seen(n);std::vector<uint32_t> parent(n,no_ref);
    std::vector<bool> plain(n);std::vector<Mat4> local(n);auto nodes=Json::array(),excluded=Json::array();
    auto visit=[&](auto&& self,uint32_t i,unsigned depth)->void {
        const auto& b=p.blocks[i];
        if(depth>16)throw Error("resource_limit","Static geometry diagnostic tree exceeds 16 levels");
        if(seen[i])fail("malformed_input","diagnostic child ref",b.offset,"Cyclic or multiply parented diagnostic child");
        seen[i]=true;
        if(b.type=="BSTriShape") {if(i!=selected)excluded.push_back(i);return;}
        const auto tail=b.type=="NiNode"?0:b.type=="BSOrderedNode"?17:b.type=="NiBillboardNode"?2:-1;
        if(tail<0)fail("unsupported_feature","diagnostic child type",b.offset,"Unknown node/leaf prevents a complete parentage check");
        auto r=reader(i);const auto is_static=static_av(r,b);Object o;auto av=p.av(r,b,o,i);local[i]=o.local;
        plain[i]=tail==0&&is_static;
        const auto nc=r.u32();count(r,nc,4,"diagnostic child list",16);std::vector<uint32_t> children;
        for(uint32_t j=0;j<nc;++j) {
            const auto q=p.ref(r,b.offset,"diagnostic child");
            if(q==no_ref)fail("malformed_input","diagnostic child ref",b.offset+r.offset()-4,"Null diagnostic child");
            children.push_back(q);
        }
        if(r.remaining()!=static_cast<size_t>(tail))fail("unsupported_feature","diagnostic node extent",b.offset+r.offset(),"Unexpected node tail");
        av["block_index"]=i;av["type"]=b.type;auto list=Json::array();for(const auto j:children)list.push_back(j);av["children"]=std::move(list);nodes.push_back(std::move(av));
        for(const auto j:children) {self(self,j,depth+1);parent[j]=i;}
    };
    visit(visit,root,0);
    if(selected>=n||!seen[selected]||p.blocks[selected].type!="BSTriShape")throw Error("invalid_arguments","Selected block is not a reachable BSTriShape");
    const auto& b=p.blocks[selected];std::vector<uint32_t> chain;
    for(auto q=parent[selected];q!=no_ref;q=parent[q])chain.push_back(q);
    std::reverse(chain.begin(),chain.end());auto ancestors=Json::array();Mat4 world;
    for(const auto q:chain) {
        if(!plain[q])fail("unsupported_feature","diagnostic ancestor",p.blocks[q].offset,"Selected path requires ordinary visible NiNodes without controllers");
        ancestors.push_back(q);world=multiply(world,local[q]);
    }
    auto r=reader(selected);if(!static_av(r,b))fail("unsupported_feature","diagnostic selected AV",b.offset,"Selected geometry is hidden or controlled");
    Object o;auto av=p.av(r,b,o,selected);auto wire=r;wire.skip(16);
    const auto skin=p.ref(wire,b.offset,"diagnostic skin");const auto shader_at=b.offset+wire.offset();const auto shader=p.ref(wire,b.offset,"diagnostic shader");
    if(skin!=no_ref)fail("unsupported_feature","diagnostic skin",shader_at-4,"Selected geometry must not be skinned");
    if(shader==no_ref||p.blocks[shader].type!="BSLightingShaderProperty")fail("unsupported_feature","diagnostic shader type",shader_at,"Selected geometry requires BSLightingShaderProperty, not effect geometry");
    auto sr=reader(shader);const auto& sb=p.blocks[shader];const auto subtype=sr.u32();
    if(has_controller(sr,sb))fail("unsupported_feature","diagnostic shader controller",sb.offset,"Selected lighting shader has a controller");
    Object so;auto sn=p.net(sr,sb.offset,so,shader);sr.skip(24);const auto textures=p.ref(sr,sb.offset,"diagnostic texture set");
    if(textures!=no_ref&&p.blocks[textures].type!="BSShaderTextureSet")fail("unsupported_feature","diagnostic texture set",sb.offset+sr.offset()-4,"Expected BSShaderTextureSet");
    p.shape(r,b,o,selected,std::move(av),false,false,true);
    if(r.remaining())fail("unsupported_feature","diagnostic block extent",b.offset+r.offset(),"Unexpected selected BSTriShape tail");
    const auto& s=p.out.shapes.back();Json alpha=nullptr;
    if(s.alpha!=no_ref) {
        const auto& ab=p.blocks[s.alpha];auto ar=reader(s.alpha);
        if(ab.type!="NiAlphaProperty"||has_controller(ar,ab))fail("unsupported_feature","diagnostic alpha type",ab.offset,"Expected uncontrolled NiAlphaProperty");
        Object ao;auto an=p.net(ar,ab.offset,ao,s.alpha);const auto flags=ar.u16();const auto threshold=ar.u8();
        if(ar.remaining())fail("unsupported_feature","diagnostic alpha extent",ab.offset+ar.offset(),"Unexpected NiAlphaProperty tail");
        alpha=Json::Object{{"block_index",s.alpha},{"flags",flags},{"blend",bool(flags&1)},{"alpha_test",bool(flags&512)},{"test_func",(flags>>10)&7},{"threshold",threshold},{"evaluated",false}};
    }
    world=multiply(world,o.local);for(float k:world.m)if(!std::isfinite(k))fail("malformed_input","diagnostic world matrix",b.offset,"Nonfinite composed transform");
    auto pos=Json::array(),uv=Json::array(),ix=Json::array();
    for(const auto& v:s.vertices){pos.push_back(vector_json(v.position));uv.push_back(uv_json(v.uv));}for(const auto k:s.indices)ix.push_back(k);
    Json part=Json::Object{{"block_index",selected},{"shape_type",b.type},{"name",s.name},{"selected",true},{"classification","static-lighting-geometry-only"},
        {"ancestors",std::move(ancestors)},{"positions",std::move(pos)},{"uvs",std::move(uv)},{"indices",std::move(ix)},
        {"source_world_matrix_row_major",matrix_json(world)},{"vertex_count",s.vertices.size()},{"triangle_count",s.indices.size()/3},
        {"shader",Json::Object{{"block_index",shader},{"type",sb.type},{"subtype",subtype},{"net",std::move(sn)},{"texture_set_ref",textures},{"evaluated",false}}},
        {"alpha",std::move(alpha)},{"material",nullptr},{"metadata",s.metadata}};
    auto blocks=Json::array();for(const auto& q:p.blocks)blocks.push_back(Json::Object{{"type",q.type},{"source_offset",q.offset},{"size",q.size}});
    return Json::Object{{"schema","bgs-scene-fo4-model-geometry/v1"},{"game","fallout4"},{"bs_version",130},{"profile","static-ninode-geometry"},
        {"source",source_json(src.source)},{"root_block",root},{"nodes",std::move(nodes)},{"selected_block",selected},{"parts",Json::Array{std::move(part)}},
        {"excluded_shape_blocks",std::move(excluded)},{"blocks",std::move(blocks)},{"graphics_device_created",false},
        {"scope","Selected static shape-local geometry and NIF matrix only. Unselected shape payloads and effects are not decoded; no material, alpha, lighting, collision, visibility or REFR evaluation."}};
}
} // namespace
Json inspect_fo4_model_geometry(ResourceProvider& provider,std::string_view logical_nif,uint32_t selected) {
    using namespace assets;
    const auto path=normalize_logical_path(logical_nif);
    if(!path.starts_with("meshes/")||!path.ends_with(".nif"))throw Error("invalid_arguments","Expected logical meshes/... NIF");
    const auto src=provider.read(path);
    if(!src)throw Error("missing_asset","Missing NIF");
    if(src->bytes.size()>1024*1024)throw Error("resource_limit","Diagnostic NIF exceeds 1 MiB");
    Parser p(*src,NifDialect::Fo4Bs130);p.read_table();
    if(p.roots.size()==1&&p.roots.front()<p.blocks.size()&&p.blocks[p.roots.front()].type=="NiNode")
        return inspect_static_ni_geometry(p,*src,selected);
    if(p.blocks.size()>64)throw Error("resource_limit","Diagnostic exceeds 64 NIF blocks");
    const auto reader=[&](uint32_t i) {const auto& b=p.blocks.at(i);return Reader(std::span(src->bytes).subspan(b.offset,b.size),b.type);};
    const auto end=[&](const Reader& r,uint32_t i) {if(r.remaining())fail("unsupported_feature","diagnostic block extent",p.blocks[i].offset+r.offset(),"Unexpected trailing data in qualified block");};
    if(p.roots.size()!=1||p.roots[0]>=p.blocks.size()||p.blocks[p.roots[0]].type!="BSLeafAnimNode")
        throw Error("unsupported_feature","Diagnostic requires one BSLeafAnimNode footer root");
    const auto root=p.roots[0];const auto& rb=p.blocks[root];auto rr=reader(root);Object ro;
    auto root_data=p.av(rr,rb,ro,root);const auto nc=rr.u32();count(rr,nc,4,"diagnostic child list",16);
    auto children=Json::array(),parts=Json::array();std::vector<bool> seen(p.blocks.size());bool matched=false;
    for(uint32_t j=0;j<nc;++j) {
        const auto i=p.ref(rr,rb.offset,"diagnostic child ref");
        if(i==no_ref||i==root||seen[i])fail("malformed_input","diagnostic child ref",rb.offset+rr.offset()-4,"Null, cyclic or duplicate child link");
        seen[i]=true;children.push_back(i);
        const auto& b=p.blocks[i];const bool lod=b.type=="BSMeshLODTriShape";
        if(!lod&&b.type!="BSTriShape")fail("unsupported_feature","diagnostic child type",b.offset,"Expected a direct BSMeshLODTriShape or BSTriShape child");
        auto r=reader(i);Object o;auto av=p.av(r,b,o,i);auto wire=r;wire.skip(28);
        const auto descriptor=wire.u64();wire.skip(10);
        const auto vertex_at=b.offset+wire.offset();
        p.shape(r,b,o,i,std::move(av),false,false,true);
        const auto& s=p.out.shapes.back();auto meta=s.metadata;
        if(s.shader==no_ref)fail("unsupported_feature","diagnostic shader ref",b.offset,"Required shader ref is null");
        const auto& sb=p.blocks[s.shader];const bool effect=sb.type=="BSEffectShaderProperty";
        if((lod&&sb.type!="BSLightingShaderProperty")||(!lod&&!effect))fail("unsupported_feature","diagnostic shader type",sb.offset,"Unqualified diagnostic shape/shader pairing");
        Json alpha=nullptr;
        if(s.alpha!=no_ref) {
            const auto& ab=p.blocks[s.alpha];if(ab.type!="NiAlphaProperty")fail("unsupported_feature","diagnostic alpha type",ab.offset,"Expected NiAlphaProperty");
            auto ar=reader(s.alpha);Object ao;auto aj=p.net(ar,ab.offset,ao,s.alpha);const auto flags=ar.u16();const auto threshold=ar.u8();end(ar,s.alpha);
            alpha=Json::Object{{"block_index",s.alpha},{"flags",flags},{"blend",bool(flags&1)},{"alpha_test",bool(flags&512)},{"test_func",(flags>>10)&7},{"threshold",threshold},{"evaluated",false},{"net",std::move(aj)}};
        }
        auto lr=Json::array();if(lod){uint64_t sum=0;const auto at=b.offset+r.offset();for(int q=0;q<3;++q){auto n=r.u32();sum+=n;lr.push_back(n);}if(sum!=s.indices.size()/3)fail("malformed_input","diagnostic LOD extent",at,"Three LOD triangle counts must sum to the indexed triangle count");}end(r,i);
        auto sr=reader(s.shader);Object so;if(lod)sr.u32();auto sn=p.net(sr,sb.offset,so,s.shader);Json material=nullptr;
        if(lod) {
            if(so.name.empty())fail("unsupported_feature","diagnostic material name",sb.offset,"Missing lighting material declaration");
            const auto key=normalize_authored_material_path(so.name);
            if(!key.ends_with(".bgsm"))fail("unsupported_feature","diagnostic material name",sb.offset,"Expected BGSM declaration");
            material=Json::Object{{"raw_name",so.name},{"logical_path",key},{"opened",false}};
        }
        Json part=Json::Object{{"block_index",i},{"shape_type",b.type},{"name",s.name},{"selected",i==selected},
            {"classification",effect?"effect-geometry-not-consumed":"lighting-lod-geometry"},
            {"shader",Json::Object{{"block_index",s.shader},{"type",sb.type},{"net",std::move(sn)},{"evaluated",false}}},
            {"alpha",std::move(alpha)},{"material",std::move(material)},{"lod_triangle_counts",std::move(lr)},
            {"vertex_count",s.vertices.size()},{"triangle_count",s.indices.size()/3},{"metadata",std::move(meta)}};
        if(i==selected){
            if(!lod)fail("unsupported_feature","diagnostic selected block",b.offset,"Only lighting LOD geometry can be selected");
            matched=true;auto pos=Json::array(),uv=Json::array(),ix=Json::array(),colors=Json::array();
            for(const auto& v:s.vertices){pos.push_back(vector_json(v.position));uv.push_back(uv_json(v.uv));}
            for(auto k:s.indices)ix.push_back(k);
            const auto stride=static_cast<size_t>(descriptor&15)*4;
            if(descriptor&(uint64_t(32)<<44)) {
                const auto off=static_cast<size_t>((descriptor>>22)&0x3c);
                for(size_t k=0;k<s.vertices.size();++k){auto raw=Json::array();for(size_t lane=0;lane<4;++lane)raw.push_back(src->bytes[vertex_at+k*stride+off+lane]);colors.push_back(std::move(raw));}
            }
            const auto world=multiply(ro.local,s.local);
            for(float k:world.m)if(!std::isfinite(k))fail("malformed_input","diagnostic world matrix",b.offset,"Nonfinite composed transform");
            part["positions"]=std::move(pos);part["uvs"]=std::move(uv);part["indices"]=std::move(ix);part["color_lanes_u8x4"]=std::move(colors);
            part["source_world_matrix_row_major"]=matrix_json(world);
        }
        parts.push_back(std::move(part));p.out.shapes.pop_back();
    }
    end(rr,root);
    if(!matched)throw Error("invalid_arguments","Selected block is not a qualified direct child of the footer root");
    auto blocks=Json::array();for(const auto& b:p.blocks)blocks.push_back(Json::Object{{"type",b.type},{"source_offset",b.offset},{"size",b.size}});
    root_data["block_index"]=root;root_data["type"]=rb.type;root_data["children"]=std::move(children);
    return Json::Object{{"schema","bgs-scene-fo4-model-geometry/v1"},{"game","fallout4"},{"bs_version",130},
        {"source",source_json(src->source)},{"root",std::move(root_data)},{"selected_block",selected},{"parts",std::move(parts)},
        {"blocks",std::move(blocks)},{"graphics_device_created",false},
        {"scope","Geometry only: selected shape-local arrays and composed NIF transform; raw color lanes and LOD counts without semantics. Effect geometry classified, no renderer/material/alpha/visibility/REFR evaluation."}};
}
std::vector<Fo4SharedInstance> read_fo4_precombined_locators(const FileData& file,Fo4PrecombinedExcludedPhysics* excluded) {
    using namespace assets;
    if(file.bytes.size()>1024*1024)throw Error("resource_limit","Precombined NIF exceeds 1 MiB");
    Parser p(file,NifDialect::Fo4Bs130);p.read_table();
    if(p.blocks.size()>128)throw Error("resource_limit","Precombined block budget exceeded");
    if(p.roots.size()!=1||p.roots.front()==no_ref||p.blocks[p.roots.front()].type!="NiNode")throw Error("unsupported_feature","Expected one precombined NiNode root");
    const bool mixed=std::any_of(p.blocks.begin(),p.blocks.end(),[](const auto& b){return b.type=="BSTriShape";});
    const bool physics=std::any_of(p.blocks.begin(),p.blocks.end(),[](const auto& b){return b.type=="BSXFlags";});
    for(const auto& b:p.blocks) {
        if(physics&&(b.type=="BSXFlags"||b.type=="bhkNPCollisionObject"||b.type=="bhkPhysicsSystem"))continue;
        if(b.type!="NiNode"&&b.type!="BSMeshLODTriShape"&&b.type!="BSTriShape"&&b.type!="BSPackedCombinedSharedGeomDataExtra"&&
           b.type!="BSLightingShaderProperty"&&b.type!="BSShaderTextureSet"&&b.type!="NiAlphaProperty")
            fail("unsupported_feature","precombined block",b.offset,"Unsupported block type in precombined NIF: "+b.type);
    }
    constexpr uint64_t shape_desc_24=0x0043b00007650408ULL, shape_desc_20=0x0041b00000650407ULL;
    constexpr std::array<float,9> identity{1,0,0,0,1,0,0,0,1};
    std::vector<bool> seen(p.blocks.size());std::vector<Fo4SharedInstance> out;
    auto reader=[&](uint32_t i){const auto& b=p.blocks[i];return Reader(std::span<const uint8_t>(file.bytes).subspan(b.offset,b.size),b.type);};
    auto check=[&](bool ok,uint32_t i,std::string_view msg){if(!ok)fail("unsupported_feature",p.blocks[i].type,p.blocks[i].offset,msg);};
    auto typed=[&](uint32_t id,std::string_view type,uint32_t from){
        check(id!=no_ref&&id<p.blocks.size()&&p.blocks[id].type==type,from,"Unexpected precombined reference type");return id;
    };
    auto finish=[&](const Reader& r,uint32_t i){check(!r.remaining(),i,"Unexpected precombined wire tail");};
    auto vec=[](Reader& r){return Vec3{finite(r),finite(r),finite(r)};};
    Fo4PrecombinedExcludedPhysics proof;
    uint32_t omitted_child=no_ref;
    if(physics){
        const auto root=p.roots.front();const auto b=p.blocks[root];auto r=reader(root);p.name(r,b.offset);
        check(r.u32()==1,root,"Expected one root BSXFlags attachment");
        const auto sx=typed(p.ref(r,b.offset,"root BSXFlags"),"BSXFlags",root);auto sr=reader(sx);
        check(p.name(sr,p.blocks[sx].offset)=="BSX"&&sr.u32()==2,sx,"Unqualified root BSXFlags");finish(sr,sx);
        proof.metadata_block=sx;seen[sx]=true;
        // Qualify the root and its two roles before traversing either subtree.
        check(r.u32()==no_ref&&r.u32()==0x500e,root,"Unexpected physics graph root profile");
        const auto t=vec(r);check(t.x==0&&t.y==0&&t.z==0,root,"Nonidentity ancestor translation is unsupported");
        std::array<float,9> rot;for(auto& f:rot)f=finite(r);
        check(rot==identity&&finite(r)==1&&r.u32()==no_ref&&r.u32()==2,root,"Expected separate visual and physics root children");
        const auto visual=typed(p.ref(r,b.offset,"visual child"),"NiNode",root);
        const auto group=p.ref(r,b.offset,"physics child");finish(r,root);
        auto claim=[&](uint32_t id,uint32_t from,std::string_view type){
            typed(id,type,from);check(id!=visual&&id!=root&&!seen[id],from,"Duplicate or cross-role physics link");seen[id]=true;
        };
        auto physics_node=[&](uint32_t i,uint32_t from,bool owner){
            check(i!=no_ref&&p.blocks[i].type=="NiNode",from,"Expected a separate physics NiNode");
            claim(i,from,"NiNode");auto n=reader(i);p.name(n,p.blocks[i].offset);
            check(n.u32()==0&&n.u32()==no_ref&&n.u32()==0x000e,i,"Unqualified physics NiNode profile");
            const auto v=vec(n);std::array<float,9> matrix;for(auto& f:matrix)f=finite(n);const auto scale=finite(n);
            check(owner?scale>0:(v.x==0&&v.y==0&&v.z==0&&matrix==identity&&scale==1),i,"Unqualified physics node transform");
            return n;
        };
        auto pr=physics_node(group,root,false);proof.branch_block=group;
        check(pr.u32()==no_ref,group,"Physics branch cannot itself own collision");
        const auto owners=pr.u32();check(owners>0&&owners<=16,group,"Unsupported physics leaf count");
        for(uint32_t j=0;j<owners;++j){
            const auto i=p.ref(pr,p.blocks[group].offset,"physics owner");auto n=physics_node(i,group,true);
            const auto collision=p.ref(n,p.blocks[i].offset,"collision object");check(n.u32()==0,i,"Physics leaf must not contain children");finish(n,i);
            claim(collision,i,"bhkNPCollisionObject");auto c=reader(collision);const auto cb=p.blocks[collision].offset;
            check(p.ref(c,cb,"collision target")==i,collision,"Collision back-reference does not match owner");
            check(c.u16()==0x88,collision,"Unqualified collision flags");
            const auto system=p.ref(c,cb,"physics system");check(c.u32()==0,collision,"Unqualified collision body ID");finish(c,collision);
            claim(system,collision,"bhkPhysicsSystem");auto h=reader(system);const auto nbytes=h.u32();
            check(nbytes==h.remaining(),system,"Physics payload length does not match block");
            check(nbytes==2768||nbytes==2816||nbytes==2880,system,"Unqualified physics payload extent");
            const auto offset=p.blocks[system].offset+h.offset();const auto opaque=h.bytes(nbytes);finish(h,system);
            proof.payloads.push_back({i,collision,system,offset,nbytes,sha256(opaque)});
        }
        finish(pr,group);omitted_child=group;
    }
    std::function<void(uint32_t,unsigned)> walk=[&](uint32_t i,unsigned depth) {
        check(i!=no_ref&&i<p.blocks.size(),p.roots.front(),"Null precombined object link");
        check(!seen[i]&&depth<=16,i,"Duplicate, cyclic or excessively deep precombined object graph");seen[i]=true;
        auto r=reader(i);const auto& b=p.blocks[i];const bool node=b.type=="NiNode",ordinary=b.type=="BSTriShape";
        check(node||ordinary||b.type=="BSMeshLODTriShape",i,"Expected a qualified NiNode or precombined shape child");
        const bool root_with_physics=physics&&i==p.roots.front();
        p.name(r,b.offset);check(r.u32()==((!node||root_with_physics)?1u:0u),i,"Unexpected AV extra list");
        if(root_with_physics)r.skip(4); // The exact root BSX reference was verified before the walk.
        const auto extra=node?no_ref:typed(p.ref(r,b.offset,"precombined extra"),"BSPackedCombinedSharedGeomDataExtra",i);
        check(r.u32()==no_ref,i,"Precombined controllers are unsupported");
        const auto flags=r.u32();check(node?(flags==0x100e||flags==0x500e):flags==(ordinary?0x020e:0x120e),i,"Unqualified precombined flags");
        const auto t=vec(r);std::array<float,9> rot;for(auto& f:rot)f=finite(r);
        check(rot==identity&&finite(r)==1,i,"Nonidentity AV rotation or scale is unsupported");
        check(r.u32()==no_ref,i,"Precombined collision dependency is unsupported");
        if(node){
            check(t.x==0&&t.y==0&&t.z==0,i,"Nonidentity ancestor translation is unsupported");
            const auto kids=r.u32();count(r,kids,4,"precombined children",128);
            for(uint32_t k=0;k<kids;++k){
                const auto child=p.ref(r,b.offset,"precombined child");
                if(root_with_physics&&k==1&&child==omitted_child)continue;
                walk(child,depth+1);
            }
            finish(r,i);return;
        }
        const auto sphere=vec(r);check(sphere.x==0&&sphere.y==0&&sphere.z==0&&finite(r)>=0,i,"Unexpected shape bound");
        check(r.u32()==no_ref,i,"Skinning is unsupported");
        const auto shader=typed(p.ref(r,b.offset,"shader"),"BSLightingShaderProperty",i);
        const auto alpha=p.ref(r,b.offset,"alpha");
        if(alpha!=no_ref||!mixed)typed(alpha,"NiAlphaProperty",i);
        // Account for ancillary links without resolving or executing a material.
        auto sr=reader(shader);const auto subtype=sr.u32();const auto sb=p.blocks[shader].offset;
        check(subtype<=1||(subtype==2&&ordinary&&!physics&&alpha!=no_ref),shader,"Unexpected lighting shader profile");
        p.name(sr,sb);check(sr.u32()==0&&sr.u32()==no_ref,shader,"Unsupported shader extra/controller");
        if(subtype==0)sr.skip(24); // Leave the existing subtype-zero metadata path unchanged.
        else {
            sr.u32();sr.u32(); // Raw flags are not draw controls in this reader.
            for(unsigned j=0;j<4;++j)finite(sr); // UV offset and scale.
        }
        const auto tex=typed(p.ref(sr,sb,"texture set"),"BSShaderTextureSet",shader);
        if(subtype!=0){
            for(unsigned j=0;j<4;++j)finite(sr); // Emissive RGB and multiplier.
            uint32_t root_material{};p.name(sr,sb,&root_material); // String table, never a block or resolved path.
            check(subtype!=2||root_material!=no_ref,shader,"Missing subtype-2 Root Material string index");
            check(sr.u32()<=3,shader,"Unqualified lighting clamp mode");
            for(unsigned j=0;j<8;++j)finite(sr); // Alpha, refraction, smoothness, specular RGB/strength, rolloff.
            const auto rim=sr.u32();
            check(std::isfinite(std::bit_cast<float>(rim)),shader,"Nonfinite lighting Rimlight");
            check(subtype!=2||rim==0x7f7fffff,shader,"Unqualified subtype-2 Rimlight layout");
            if(rim==0x7f7fffff)finite(sr); // Conditional Backlight f32.
            for(unsigned j=0;j<8;++j)finite(sr); // Palette, Fresnel and six BS130 Wetness fields.
            if(subtype==1){
                finite(sr); // Environment map scale; not present on subtype 2.
                const auto ssr=sr.u8(),wet_ssr=sr.u8();
                check(ssr<=1&&wet_ssr<=1,shader,"Unqualified lighting SSR flags");
            }
            finish(sr,shader);
        }
        if(alpha!=no_ref){
            auto ar=reader(alpha);p.name(ar,p.blocks[alpha].offset);
            check(ar.u32()==0&&ar.u32()==no_ref,alpha,"Unsupported alpha extra/controller");ar.skip(3);finish(ar,alpha);seen[alpha]=true;
        }
        auto tr=reader(tex);const auto paths=tr.u32();
        check(subtype!=2||paths==10,tex,"Unqualified subtype-2 texture set layout");
        count(tr,paths,4,"precombined texture strings",32);for(uint32_t k=0;k<paths;++k)tr.sized_string(4096);finish(tr,tex);
        seen[shader]=seen[tex]=true;
        const auto shape_desc=r.u64();
        check(subtype!=2||shape_desc==shape_desc_20,i,"Unqualified subtype-2 shape descriptor");
        // The 20-byte external lane belongs to this exact descriptor pair, not to
        // whether another shape in the file uses a different role.
        check(shape_desc==shape_desc_24||shape_desc==shape_desc_20,i,"Unsupported precombined shape descriptor");
        const uint32_t triangles=r.u32(),vertices=r.u16();check(r.u32()==0,i,"Inline geometry is unsupported");
        std::array<uint32_t,3> counts{};if(!ordinary)for(auto& c:counts)c=r.u32();finish(r,i);
        check(!seen[extra],extra,"Shared extra block cannot be owned by two shapes");seen[extra]=true;
        auto x=reader(extra);p.name(x,p.blocks[extra].offset);
        check(x.u64()==shape_desc&&x.u32()==vertices&&x.u32()==triangles,extra,"Shape and packed extra totals disagree");
        // The shared geometry declaration has two opaque u32s and no flag-dependent layout.
        // Admit only independently verified pairs; this does not authorize flag semantics.
        const auto f1=x.u32(),f2=x.u32();
        const bool legacy=(f1==0&&f2==0)||(f1==0x40a00000&&f2==0x40400000);
        const bool additional=(f1==0x40a00000&&f2==0x40a00000)||
            (f1==0x3f800000&&f2==0x40a00000)||(f1==0x40400000&&f2==0x40400000);
        // The multi-descriptor variant still requires the isolated physics profile.
        // The other pair is qualified for one 24-byte LOD descriptor in either
        // graph. Neither opaque pair specifies draw behavior.
        const bool isolated=!proof.payloads.empty()&&shape_desc==shape_desc_24;
        const bool separated_multi=isolated&&f1==0x41200000&&f2==0x40800000;
        const bool opaque_lod_single=shape_desc==shape_desc_24&&!ordinary&&f1==0x41700000&&f2==0x40800000;
        check(separated_multi||opaque_lod_single||(ordinary?(f1==0&&f2==0):(legacy||additional)),extra,"Unqualified packed flags");
        const auto descriptors=x.u32();
        check(descriptors!=0,extra,"Missing packed descriptor");
        if(separated_multi)check(descriptors==3||descriptors==4,extra,"Unqualified separated shared descriptor count");
        if(opaque_lod_single)check(descriptors==1,extra,isolated?"Unqualified separated shared descriptor count":"Unqualified opaque LOD descriptor count");
        if(ordinary&&!separated_multi)check(descriptors==1,extra,"Ordinary shape requires one descriptor");
        if(descriptors>3&&!separated_multi)fail("resource_limit","precombined descriptor count",p.blocks[extra].offset,"Precombined descriptor count exceeds 3");
        struct Selector { uint32_t filename_hash,psg_offset; size_t source_offset; };
        std::array<Selector,4> selectors{};
        const auto extra_offset=p.blocks[extra].offset;
        for(uint32_t j=0;j<descriptors;++j){
            const auto source_offset=extra_offset+x.offset();
            selectors[j]={x.u32(),x.u32(),source_offset};
        }
        uint64_t weighted_vertices=0,weighted_triangles=0;
        std::array<uint64_t,3> weighted_bands{};
        // Selectors precede the variable-size data array. Pair by source ordinal,
        // never by file offset, geometry ID, or transform count.
        for(uint32_t ordinal=0;ordinal<descriptors;++ordinal){
            const auto row_offset=extra_offset+x.offset();const auto& selector=selectors[ordinal];
            Fo4SharedLocator g;g.filename_hash=selector.filename_hash;g.psg_offset=selector.psg_offset;g.vertices=x.u32();
            check(g.vertices>0&&g.vertices<=4096&&x.u32()==3,extra,"Unsupported vertex count or LOD band count");
            uint32_t next=0;
            for(unsigned j=0;j<3;++j){
                const auto count=x.u32(),start=x.u32();
                // Empty bands carry no indices. Accept the two observed source spellings,
                // and preserve the wire value for consumers; nonempty spans remain contiguous.
                check(count<=8192&&(start==next||(!count&&start==0)),extra,"Unsupported LOD index span");
                g.bands[j]={start,count};next+=count*3;
            }
            g.triangles=next/3;check(g.triangles&&g.triangles<=8192,extra,"Empty or oversized geometry");
            const auto copies=x.u32();check(copies>0&&copies<=16,extra,"Unsupported combined instance count");
            if(ordinary)check((separated_multi?copies<=4:copies==1)&&g.bands[0].triangle_count==g.triangles&&g.bands[1].index_start==0&&g.bands[2].index_start==0,
                extra,"Unqualified ordinary source slot or transform count");
            if(out.size()+copies>32)throw Error("resource_limit","Precombined instance budget exceeded");
            weighted_vertices+=uint64_t(g.vertices)*copies;weighted_triangles+=uint64_t(g.triangles)*copies;
            for(unsigned j=0;j<3;++j)weighted_bands[j]+=uint64_t(g.bands[j].triangle_count)*copies;
            const auto first=out.size();
            for(uint32_t j=0;j<copies;++j){
                Fo4SharedInstance s;s.shape_block=i;s.extra_block=extra;s.combined_source_offset=extra_offset+x.offset();
                s.has_packed_flags_raw=additional||separated_multi||opaque_lod_single;s.packed_flags_raw={f1,f2};s.ordinary_shape=ordinary;
                s.has_descriptor_source=descriptors>1;s.descriptor_ordinal=ordinal;
                s.locator_source_offset=selector.source_offset;s.object_data_source_offset=row_offset;
                s.palette_scale=finite(x);for(auto& f:s.rotation)f=finite(x);
                s.translation=vec(x);s.scale=finite(x);s.bounding_sphere_center=vec(x);s.bounding_sphere_radius=finite(x);
                check(s.scale>0&&s.bounding_sphere_radius>=0,extra,"Invalid scale or sphere radius");
                for(unsigned a=0;a<3;++a)for(unsigned b0=0;b0<3;++b0){
                    double dot=0;for(unsigned k=0;k<3;++k)dot+=double(s.rotation[3*a+k])*s.rotation[3*b0+k];
                    check(std::abs(dot-(a==b0?1:0))<0.002,extra,"Combined rotation is not orthonormal");
                }
                const auto& a=s.rotation;
                check(a[0]*(a[4]*a[8]-a[5]*a[7])-a[1]*(a[3]*a[8]-a[5]*a[6])+a[2]*(a[3]*a[7]-a[4]*a[6])>0,extra,"Combined reflection is unsupported");
                out.push_back(s);
            }
            g.vertex_desc=x.u64();
            check(g.vertex_desc==(shape_desc==shape_desc_20?fo4_psg_desc_20:fo4_psg_desc_24),extra,"Unsupported external PSG descriptor");
            for(size_t j=first;j<out.size();++j)out[j].geometry=g;
        }
        finish(x,extra);
        check(weighted_vertices==vertices&&weighted_triangles==triangles,extra,"Combined counts differ from shape");
        if(!ordinary)for(unsigned j=0;j<3;++j)check(weighted_bands[j]==counts[j],extra,"Combined LOD totals differ from shape");
    };
    walk(p.roots.front(),0);
    if(out.empty()||std::find(seen.begin(),seen.end(),false)!=seen.end())throw Error("unsupported_feature","Empty or unaccounted precombined graph");
    if(excluded)*excluded=std::move(proof);
    return out;
}

SkyrimTerrainLand load_skyrim_terrain_land(ResourceProvider& provider,std::string_view game,std::string_view logical_btr) {
    if(game!="skyrim-se-classic"&&game!="skyrim-ng")throw Error("unsupported_game","BTR land requires an explicit Skyrim SE classic or NG input line");
    const auto logical=normalize_logical_path(logical_btr);
    if(!logical.starts_with("meshes/terrain/")||!logical.ends_with(".btr"))
        throw Error("unsupported_format","BTR land requires a meshes/terrain/... .btr logical path");
    auto file=provider.read(logical);
    if(!file)throw Error("missing_asset","Resource provider returned no BTR",Json::Object{{"logical_path",logical}});
    try {
        assets::Parser parser(*file,assets::NifDialect::SkyrimSeClassicBs100);
        // Both editions ship the direct LAND child as either `land` or `Land`.
        auto land=parser.terrain<SkyrimTerrainLand,true>();
        land.source=file->source;land.game=game;land.provider_scope=provider.scope();return land;
    }catch(const Error& e){throw Error(e.code(),e.what(),Json::Object{{"logical_path",logical},{"detail",e.context()}});}
}
Fo4TerrainLand load_fo4_terrain_land(ResourceProvider& provider,std::string_view logical_btr) {
    const auto logical=normalize_logical_path(logical_btr);
    if(!logical.starts_with("meshes/terrain/")||!logical.ends_with(".btr"))
        throw Error("unsupported_format","BTR land requires a meshes/terrain/... .btr logical path");
    auto file=provider.read(logical);
    if(!file)throw Error("missing_asset","Resource provider returned no BTR",Json::Object{{"logical_path",logical}});
    try {
        assets::Parser parser(*file,assets::NifDialect::Fo4Bs130);
        auto land=parser.terrain<Fo4TerrainLand>();land.source=file->source;land.game="fallout4";land.provider_scope=provider.scope();return land;
    }catch(const Error& e){throw Error(e.code(),e.what(),Json::Object{{"logical_path",logical},{"detail",e.context()}});}
}
namespace {
template<class Land> Json terrain_land_json(const Land& land) {
    constexpr bool fo4=std::is_same_v<Land,Fo4TerrainLand>;
    auto positions=Json::array(),uvs=Json::array(),indices=Json::array(),slots=Json::array(),keys=Json::array();
    for(const auto& v:land.vertices){positions.push_back(assets::vector_json(v.position));uvs.push_back(assets::uv_json(v.uv));}
    for(const auto i:land.indices)indices.push_back(i);
    for(size_t k=0;k<land.texture_slots.size();++k){slots.push_back(land.texture_slots[k]);keys.push_back(land.texture_keys[k].empty()?Json(nullptr):Json(land.texture_keys[k]));}
    Json water=nullptr;
    if(land.has_water){
        auto shapes=Json::array();for(auto w:land.water_shapes)shapes.push_back(w);
        water=Json::Object{{"root_block",land.water_root},{"shape_blocks",std::move(shapes)},{"status","unsupported_not_decoded"}};
        if constexpr(fo4) {auto effects=Json::array();for(auto e:land.water_effects)effects.push_back(e);water["effect_blocks"]=std::move(effects);}
        if(!land.water_ignored.empty())water["reason"]=land.water_ignored;
    }
    Json data=Json::Object{{"schema",fo4?"bgs-scene-fo4-terrain-land/v1":"bgs-scene-skyrim-terrain-land/v1"},{"game",land.game},{"provider_scope",land.provider_scope},{"source",assets::source_json(land.source)},
        {"root_block",land.root_block},{"land_block",land.land_block},{"bound_block",land.bound_block},{"shader_block",land.shader_block},{"texture_set_block",land.texture_set_block},
        {"positions",std::move(positions)},{"uvs",std::move(uvs)},{"indices",std::move(indices)},{"source_world_matrix_row_major",assets::matrix_json(land.source_world)},
        {"vertex_count",land.vertices.size()},{"triangle_count",land.indices.size()/3},{"ignored_water",std::move(water)},
        {"texture_slots",std::move(slots)},{"texture_keys",std::move(keys)},{"shader_subtype",18},{"shader_flags",Json::Array{land.shader_flags1,land.shader_flags2}},
        {"shader_uv_offset",assets::uv_json(land.shader_uv_offset)},{"shader_uv_scale",assets::uv_json(land.shader_uv_scale)},
        {"unknown_vertex_word",Json::Object{{"byte_offset",fo4?6:12},{"byte_width",fo4?2:4},{"status","not_interpreted_or_exported"}}},
        {"scope","Object-space XYZ, stored half UV widened without remapping and triangle order unchanged; matrix is source parent*local, not CELL or absolute tile placement; shader tail, texture decoding and rendering are not evaluated"}};
    if constexpr(fo4)data["bs_version"]=130;
    if constexpr(fo4) {
        if(!land.ignored_blocks.empty()||!land.ignored_children.empty()) {
            auto ignored=Json::object();
            auto blocks_out=Json::array();for(const auto& type:land.ignored_blocks)blocks_out.push_back(type);
            auto children_out=Json::array();for(const auto& type:land.ignored_children)children_out.push_back(type);
            ignored["blocks"]=std::move(blocks_out);
            ignored["children"]=std::move(children_out);
            data["ignored_authored"]=std::move(ignored);
        }
    }
    return data;
}
}
Json skyrim_terrain_land_to_json(const SkyrimTerrainLand& land) {return terrain_land_json(land);}
Json fo4_terrain_land_to_json(const Fo4TerrainLand& land) {return terrain_land_json(land);}
Fo4TerrainWater load_fo4_terrain_water(ResourceProvider& provider,std::string_view logical_btr) {
    const auto logical=normalize_logical_path(logical_btr);
    if(!logical.starts_with("meshes/terrain/")||!logical.ends_with(".btr"))
        throw Error("unsupported_format","BTR water requires a meshes/terrain/... .btr logical path");
    auto file=provider.read(logical);
    if(!file)throw Error("missing_asset","Resource provider returned no BTR",Json::Object{{"logical_path",logical}});
    try {
        assets::Parser parser(*file,assets::NifDialect::Fo4Bs130);
        Fo4TerrainWater result;parser.terrain<Fo4TerrainLand>(&result.water);
        result.source=file->source;result.provider_scope=provider.scope();return result;
    }catch(const Error& e){throw Error(e.code(),e.what(),Json::Object{{"logical_path",logical},{"detail",e.context()}});}
}
Json fo4_terrain_water_to_json(const Fo4TerrainWater& projection) {
    Json water=nullptr;
    std::string_view schema="bgs-scene-fo4-terrain-water/v1";
    if(projection.water){
        const auto& w=*projection.water;
        auto positions=Json::array(),indices=Json::array(),words=Json::array(),ancestry=Json::array();
        for(const auto& v:w.positions)positions.push_back(assets::vector_json(v));
        for(auto i:w.indices)indices.push_back(uint32_t(i));
        for(auto v:w.opaque_fourth_halfword)words.push_back(uint32_t(v));
        for(size_t k=0;k<w.ancestry.size();++k)ancestry.push_back(Json::Object{{"block_index",w.ancestry[k]},{"local_matrix_row_major",assets::matrix_json(w.local_matrices[k])}});
        water=Json::Object{{"root_block",w.ancestry[0]},{"water_root_block",w.ancestry[1]},{"shape_block",w.ancestry[2]},{"effect_block",w.effect_block},
            {"ancestry",std::move(ancestry)},{"source_world_matrix_row_major",assets::matrix_json(w.source_world)},
            {"positions",std::move(positions)},{"indices",std::move(indices)},{"opaque_fourth_halfword_u16",std::move(words)},
            {"vertex_count",w.positions.size()},{"triangle_count",w.indices.size()/3},
            {"effect",Json::Object{{"source_offset",w.effect_source_offset},{"bytes",w.effect_bytes},{"raw_hex",w.effect_raw_hex}}}};
        if(!w.segments.empty()){
            schema="bgs-scene-fo4-terrain-water-segmented/v1";
            auto entries=Json::array();
            for(size_t i=0;i<w.segments.size();++i){const auto& s=w.segments[i];entries.push_back(Json::Object{{"segment_index",i},{"start_index",s.start_index},{"primitive_count",s.primitive_count},{"parent_array_index",s.parent_array_index},{"subsegment_count",s.subsegment_count}});}
            water["segment_table"]=Json::Object{{"raw_first_counter",w.raw_first_counter},{"segment_count",w.segments.size()},{"total_segments",w.segments.size()},{"entries",std::move(entries)}};
        }
    }
    return Json::Object{{"schema",schema},{"game","fallout4"},{"bs_version",130},
        {"source",assets::source_json(projection.source)},{"provider_scope",projection.provider_scope},
        {"status",projection.water?"complete":"no_water_branch"},{"water",std::move(water)}};
}
SkyrimTerrainWater load_skyrim_terrain_water(ResourceProvider& provider,std::string_view game,std::string_view logical_btr) {
    if(game!="skyrim-se-classic"&&game!="skyrim-ng")throw Error("unsupported_game","BS100 WATER requires an explicit Skyrim SE input line");
    const auto logical=normalize_logical_path(logical_btr);
    if(!logical.starts_with("meshes/terrain/")||!logical.ends_with(".btr"))
        throw Error("unsupported_format","BTR water requires a meshes/terrain/... .btr logical path");
    auto file=provider.read(logical);
    if(!file)throw Error("missing_asset","Resource provider returned no BTR",Json::Object{{"logical_path",logical}});
    try {
        assets::Parser parser(*file,assets::NifDialect::SkyrimSeClassicBs100);
        SkyrimTerrainWater result;
        // Finish land and block-closure validation before publishing any water.
        parser.terrain<SkyrimTerrainLand,true>(nullptr,&result);
        result.source=file->source;result.game=game;result.provider_scope=provider.scope();return result;
    }catch(const Error& e){throw Error(e.code(),e.what(),Json::Object{{"logical_path",logical},{"detail",e.context()}});}
}
Json skyrim_terrain_water_to_json(const SkyrimTerrainWater& projection) {
    auto encode=[](const SkyrimTerrainWaterShape& w) {
        auto positions=Json::array(),indices=Json::array(),ancestry=Json::array();
        for(const auto& v:w.positions)positions.push_back(assets::vector_json(v));
        for(auto i:w.indices)indices.push_back(uint32_t(i));
        for(size_t k=0;k<w.ancestry.size();++k)ancestry.push_back(Json::Object{{"block_index",w.ancestry[k]},{"local_matrix_row_major",assets::matrix_json(w.local_matrices[k])}});
        auto shape=Json::Object{{"root_block",w.ancestry[0]},{"water_root_block",w.ancestry[1]},{"shape_block",w.ancestry[2]},
            {"ancestry",std::move(ancestry)},{"source_world_matrix_row_major",assets::matrix_json(w.source_world)},
            {"positions",std::move(positions)},{"indices",std::move(indices)},{"vertex_count",w.positions.size()},{"triangle_count",w.indices.size()/3}};
        if(w.segments){
            auto segments=Json::array();
            for(size_t i=0;i<w.segments->size();++i){const auto& s=(*w.segments)[i];
                segments.push_back(Json::Object{{"segment_index",i},{"flags",uint32_t(s.flags)},{"start_index",s.start_index},{"triangle_count",s.triangle_count}});}
            shape["segments"]=std::move(segments);
        }
        return Json(std::move(shape));
    };
    Json water=nullptr;
    const bool segmented=!projection.segmented_shapes.empty();
    if(segmented){
        auto shapes=Json::array();
        for(const auto& s:projection.segmented_shapes) shapes.push_back(encode(s));
        water=Json::Object{{"shapes",std::move(shapes)}};
    }else if(projection.water)water=encode(*projection.water);
    return Json::Object{{"schema",segmented?"bgs-scene-skyrim-terrain-water-segmented/v1":"bgs-scene-skyrim-terrain-water/v1"},{"game",projection.game},{"bs_version",100},
        {"source",assets::source_json(projection.source)},{"provider_scope",projection.provider_scope},
        {"status",(segmented||projection.water)?"complete":"no_water_branch"},{"water",std::move(water)},
        {"scope","Object-space XYZ and stored triangle order; matrix is chunk * WATER * shape; archive grid offset, water shader, textures and rendering are not evaluated"}};
}
namespace {
Fo4ObjectLod load_object_lod(ResourceProvider& provider,std::string_view logical_bto,bool partial) {
    const auto logical=normalize_logical_path(logical_bto);
    if(!logical.starts_with("meshes/terrain/")||!logical.ends_with(".bto"))
        throw Error("unsupported_format","Object LOD requires a meshes/terrain/... .bto logical key");
    auto file=provider.read(logical);
    if(!file)throw Error("missing_asset","Resource provider returned no BTO",Json::Object{{"logical_path",logical}});
    try {
        assets::Parser parser(*file,assets::NifDialect::Fo4Bs130);auto result=parser.object_lod(partial);
        result.source=file->source;result.provider_scope=provider.scope();return result;
    }catch(const Error& e){throw Error(e.code(),e.what(),Json::Object{{"logical_path",logical},{"detail",e.context()}});}
}
Json object_lod_json(const Fo4ObjectLod& source,bool partial) {
    if(!partial&&!source.omitted_parts.empty())throw Error("unsupported_feature","Strict object LOD output cannot contain omitted parts");
    auto parts=Json::array();
    for(const auto& p:source.parts) {
        auto positions=Json::array(),uvs=Json::array(),indices=Json::array(),slots=Json::array(),keys=Json::array(),segments=Json::array();
        for(const auto& v:p.vertices){positions.push_back(assets::vector_json(v.position));uvs.push_back(assets::uv_json(v.uv));}
        for(auto index:p.indices)indices.push_back(index);
        for(size_t k=0;k<p.texture_slots.size();++k){slots.push_back(p.texture_slots[k]);keys.push_back(p.texture_keys[k].empty()?Json(nullptr):Json(p.texture_keys[k]));}
        for(size_t k=0;k<p.segments.size();++k){const auto& s=p.segments[k];segments.push_back(Json::Object{{"segment_index",k},{"start_index",s.start_index},
            {"primitive_count",s.primitive_count},{"parent_array_index",s.parent_array_index},{"subsegment_count",s.subsegment_count}});}
        Json alpha=nullptr;int64_t alpha_ref=-1;
        if(p.alpha) {
            const auto& a=*p.alpha;alpha_ref=a.block_index;const auto test=(a.flags>>10)&7;
            constexpr std::string_view funcs[]={"ALWAYS","LESS","EQUAL","LEQUAL","GREATER","NOTEQUAL","GEQUAL","NEVER"};
            alpha=Json::Object{{"block_index",a.block_index},{"flags",a.flags},{"threshold_8bit",a.threshold},
                {"blend_enabled",(a.flags&1)!=0},{"test_enabled",(a.flags&(1<<9))!=0},{"test_function",test},{"test_name",funcs[test]},
                {"source_blend_code",(a.flags>>1)&15},{"destination_blend_code",(a.flags>>5)&15}};
        }
        parts.push_back(Json::Object{{"block_index",p.block_index},{"type","BSSubIndexTriShape"},{"name",p.name},{"ancestors",Json::Array{p.ancestors[0],p.ancestors[1]}},
            {"positions",std::move(positions)},{"uvs",std::move(uvs)},{"indices",std::move(indices)},{"vertex_count",p.vertices.size()},{"triangle_count",p.indices.size()/3},
            {"source_local_matrix_row_major",assets::matrix_json(p.source_local)},{"source_world_matrix_row_major",assets::matrix_json(p.source_world)},
            {"shader_ref",p.shader_ref},{"alpha_ref",alpha_ref},{"texture_set_ref",p.texture_set_ref},
            {"texture_slots",std::move(slots)},{"texture_keys",std::move(keys)},{"shader_subtype",0},{"shader_flags",Json::Array{p.shader_flags1,p.shader_flags2}},
            {"shader_uv_offset",assets::uv_json(p.shader_uv_offset)},{"shader_uv_scale",assets::uv_json(p.shader_uv_scale)},
            {"segment_table",Json::Object{{"raw_first_counter",p.raw_segment_counter},{"segment_count",p.segments.size()},{"total_segments",p.segments.size()},
                {"entries",std::move(segments)}}},{"alpha",std::move(alpha)}});
    }
    auto ignored_colors=Json::array();
    for(auto b:source.ignored_vertex_colors)ignored_colors.push_back(b);
    Json data=Json::Object{{"schema",partial?"bgs-scene-fo4-object-lod-partial/v1":"bgs-scene-fo4-object-lod/v1"},{"game","fallout4"},{"bs_version",130},
        {"source",assets::source_json(source.source)},{"provider_scope",source.provider_scope},{"root_block",source.root_block},{"parts",std::move(parts)},{"blocks",source.blocks},
        {"ignored_vertex_colors",std::move(ignored_colors)},
        {"denominator",Json::Object{{"all_blocks",source.block_count},{"classified_blocks",source.block_count},{"all_shapes",source.parts.size()+source.omitted_parts.size()},
            {"supported_mesh_streams",source.parts.size()},{"skipped_mesh_streams",source.omitted_parts.size()}}},
        {"scope","Compiled object LOD streams only; not individual REFRs. Source XYZ/UV and winding are unchanged; no new placement, atlas load or alpha evaluation; authored vertex-colour lanes are dropped and listed per shape"}};
    if(partial) {
        auto omitted=Json::array();
        for(const auto& o:source.omitted_parts) {
            const auto& t=o.toggle_ref;
            omitted.push_back(Json::Object{{"block_index",o.block_index},{"type","BSSubIndexTriShape"},{"name",o.name},{"ancestors",Json::Array{o.ancestors[0],o.ancestors[1]}},
                {"source_offset",o.source_offset},{"vertex_count",o.vertex_count},{"triangle_count",o.triangle_count},{"reason","unresolved_toggle_ref"},
                {"toggle_ref",Json::Object{{"block_index",t.block_index},{"name","ToggleRefID"},{"value_u32",t.value_u32},{"source_offset",t.source_offset},
                    {"raw_hex",t.raw_hex},{"state","unresolved"}}}});
        }
        data["complete"]=source.omitted_parts.empty();data["omitted_parts"]=std::move(omitted);
    }
    return data;
}
}
Fo4ObjectLod load_fo4_object_lod(ResourceProvider& p,std::string_view key) {return load_object_lod(p,key,false);}
Fo4ObjectLod load_fo4_object_lod_partial(ResourceProvider& p,std::string_view key) {return load_object_lod(p,key,true);}
namespace {
Json inspect_bs100_objects(ResourceProvider& provider,std::string_view game,std::string_view logical_bto,bool diagnostic_geometry,bool partial=false) {
    if(game!="skyrim-se-classic"&&game!="skyrim-ng")throw Error("unsupported_game","BS100 object LOD requires an explicit Skyrim SE classic or NG input line");
    const auto logical=normalize_logical_path(logical_bto);
    if(!logical.starts_with("meshes/terrain/")||logical.find("/objects/")==std::string::npos||!logical.ends_with(".bto"))
        throw Error("unsupported_format","Skyrim object LOD requires a meshes/terrain/.../objects/... .bto key");
    const auto file=provider.read(logical);
    if(!file)throw Error("missing_asset","Resource provider returned no BTO",Json::Object{{"logical_path",logical}});
    try {
        assets::Parser parser(*file,assets::NifDialect::SkyrimSeClassicBs100);auto data=partial?parser.skyrim_object_lod_partial(game):parser.skyrim_object_lod(game,diagnostic_geometry);
        data["source"]=assets::source_json(file->source);data["provider_scope"]=provider.scope();return data;
    }catch(const Error& e){throw Error(e.code(),e.what(),Json::Object{{"logical_path",logical},{"detail",e.context()}});}
}
}
Json inspect_skyrim_object_lod(ResourceProvider& provider,std::string_view game,std::string_view key) {
    return inspect_bs100_objects(provider,game,key,false);
}
Json inspect_skyrim_object_lod_partial(ResourceProvider& provider,std::string_view game,std::string_view key) {
    return inspect_bs100_objects(provider,game,key,false,true);
}
Json inspect_skyrim_classic_object_geometry(ResourceProvider& provider,std::string_view key) {
    return inspect_bs100_objects(provider,"skyrim-se-classic",key,true);
}
Json inspect_skyrim_ng_object_lod(ResourceProvider& provider,std::string_view logical_bto) {
    return inspect_skyrim_object_lod(provider,"skyrim-ng",logical_bto);
}
Json fo4_object_lod_to_json(const Fo4ObjectLod& source) {return object_lod_json(source,false);}
Json fo4_object_lod_partial_to_json(const Fo4ObjectLod& source) {return object_lod_json(source,true);}
} // namespace bgs::scene
