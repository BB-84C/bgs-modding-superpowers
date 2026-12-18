#include "bgs_scene/scene_package.hpp"
#include "export_profile.hpp"
#include "bgs_scene/instances.hpp"
#include "bgs_scene/starfield_geometry.hpp"
#include <windows.h>
#include <bcrypt.h>
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <limits>
#include <map>
#include <set>
#include <tuple>
#include <type_traits>

namespace bgs::scene {
#ifdef BGS_SCENE_PACKAGE_TEST_HOOKS
namespace package_test {
void staging_enter();
void emission_enter();
void payload_written(uint64_t bytes);
bool defer_admission_for_counterfactual();
}
#endif
namespace package_detail {
namespace fs=std::filesystem;
using CoreJson=bgs::scene::Json;
// Private output tree: core Json intentionally has no visitor/bounded dump API.
// Never call its unbounded composite dump and check the size afterwards. Only
// fixed-size numeric scalars use core formatting, keeping its exact number text.
class Json {
public:
    using Object=std::map<std::string,Json,std::less<>>;
    using Array=std::vector<Json>;
private:
    using Value=std::variant<std::nullptr_t,bool,int64_t,uint64_t,double,std::string,Object,Array>;
    Value value_{nullptr};
    struct Sink {
        std::string text;
        uint64_t cap;
        std::string_view budget;
        bool caller;
        uint64_t base;
        // Counting mode measures the complete serialization without retaining it, so a
        // caller that overflowed a budget learns the exact size it would need instead of
        // only the offset where serialization stopped.
        bool counting{};
        uint64_t measured{};
        void append(std::string_view part) {
            if(counting) {measured+=part.size();return;}
            if(part.size()>cap-text.size())throw Error("resource_limit","Bounded manifest serialization exceeded budget",
                CoreJson::Object{{"name",budget},{"limit",base+cap},{"origin",caller?"caller":"default"},
                    {"observed",base+text.size()},{"requested",base+uint64_t(text.size())+part.size()}});
            text.append(part);
        }
        void character(char c){append(std::string_view(&c,1));}
        void quoted(std::string_view s) {
            if(!is_valid_utf8(s))throw Error("invalid_arguments","Manifest text must be UTF-8");
            character('"');constexpr char hex[]="0123456789abcdef";
            for(unsigned char c:s)switch(c) {
                case '"':append("\\\"");break;case '\\':append("\\\\");break;
                case '\b':append("\\b");break;case '\f':append("\\f");break;
                case '\n':append("\\n");break;case '\r':append("\\r");break;case '\t':append("\\t");break;
                default:if(c<0x20){const char escape[]{'\\','u','0','0',hex[c>>4],hex[c&15]};append(std::string_view(escape,6));}
                    else character(char(c));
            }
            character('"');
        }
    };
    void append(Sink& sink,size_t depth)const {
        if(depth>32)throw Error("resource_limit","Manifest nesting exceeds v1 depth");
        std::visit([&](const auto& value){using T=std::decay_t<decltype(value)>;
            if constexpr(std::same_as<T,std::nullptr_t>)sink.append("null");
            else if constexpr(std::same_as<T,bool>)sink.append(value?"true":"false");
            else if constexpr(std::same_as<T,std::string>)sink.quoted(value);
            else if constexpr(std::same_as<T,Object>){sink.character('{');bool first=true;for(const auto& [key,item]:value){
                if(!first)sink.character(',');first=false;sink.quoted(key);sink.character(':');item.append(sink,depth+1);}sink.character('}');}
            else if constexpr(std::same_as<T,Array>){sink.character('[');bool first=true;for(const auto& item:value){
                if(!first)sink.character(',');first=false;item.append(sink,depth+1);}sink.character(']');}
            else sink.append(CoreJson(value).dump()); // numeric scalar, at most 128 bytes
        },value_);
    }
public:
    Json()=default;
    Json(std::nullptr_t){}
    Json(bool v):value_(v){}
    template<std::signed_integral T> requires(!std::same_as<T,bool>) Json(T v):value_(int64_t(v)){}
    template<std::unsigned_integral T> requires(!std::same_as<T,bool>) Json(T v):value_(uint64_t(v)){}
    Json(double v):value_(v){if(!std::isfinite(v))throw Error("invalid_arguments","Nonfinite manifest number");}
    Json(const char* v):Json(std::string(v)){}
    Json(std::string_view v):Json(std::string(v)){}
    Json(std::string v):value_(std::move(v)){}
    Json(Object v):value_(std::move(v)){}
    Json(Array v):value_(std::move(v)){}
    static Json object(){return Object{};}
    static Json array(){return Array{};}
    Json& operator[](std::string_view key){return std::get<Object>(value_)[std::string(key)];}
    Json& at(size_t i){return std::get<Array>(value_).at(i);}
    void push_back(Json v){std::get<Array>(value_).push_back(std::move(v));}
    std::string dump_bounded(uint64_t cap,std::string_view budget,bool caller,uint64_t base=0)const {
        Sink sink{{},cap,budget,caller,base};
        try { append(sink,0); return std::move(sink.text); }
        catch(const Error& error) {
            // Only a budget refusal gets the second measuring pass: the caller uses the
            // complete size to cut the request into packages that do fit.
            Sink total{{},std::numeric_limits<uint64_t>::max(),budget,caller,base,true};
            append(total,0);
            CoreJson context=error.context();context["required"]=base+total.measured;
            throw Error(error.code(),error.what(),std::move(context));
        }
    }
    // Only the small public receipt's counts/budgets cross back to core Json.
    CoreJson to_core()const {
        return std::visit([](const auto& v)->CoreJson {using T=std::decay_t<decltype(v)>;
            if constexpr(std::same_as<T,Object>){auto o=CoreJson::object();for(const auto& [k,x]:v)o[k]=x.to_core();return o;}
            else if constexpr(std::same_as<T,Array>){auto a=CoreJson::array();for(const auto& x:v)a.push_back(x.to_core());return a;}
            else return CoreJson(v);
        },value_);
    }
};
constexpr uint64_t exact_integer=9007199254740991ULL;
constexpr std::array<const char*,5> roles{"color","normal","roughness","metalness","occlusion"};
void require(bool value,std::string_view message,std::string_view code="malformed_input") {
    if(!value)throw Error(std::string(code),std::string(message));
}
uint64_t add(uint64_t a,uint64_t b) {
    require(a<=exact_integer&&b<=exact_integer-a,"Package byte/count addition overflow","resource_limit");return a+b;
}
uint64_t mul(uint64_t a,uint64_t b) {
    require(a<=exact_integer&&(!a||b<=exact_integer/a),"Package byte/count multiplication overflow","resource_limit");return a*b;
}
void finite(float f) {require(std::isfinite(f),"Nonfinite package float");}
void unit(float f) {require(std::isfinite(f)&&f>=0&&f<=1,"Material value outside [0,1]","invalid_lit_binding");}
void hash_string(const std::string& h) {require(h.size()==64&&h.find_first_not_of("0123456789abcdef")==std::string::npos,"Invalid SHA256","invalid_arguments");}
Json vec(Vec2 v){finite(v.x);finite(v.y);return Json::Array{v.x,v.y};}
Json floats(const std::array<float,4>& a){auto j=Json::array();for(float f:a){finite(f);j.push_back(f);}return j;}
Json matrix(const Mat4& m){auto j=Json::array();for(float f:m.m){finite(f);j.push_back(f);}return j;}
void identifier(const std::string& id) {
    const AssetPlacement p{id,Mat4{}};validate_asset_placements(std::span<const AssetPlacement>(&p,1));
}
void logical(const std::string& name,std::string_view prefix,std::string_view suffix) {
    require(normalize_logical_path(name)==name&&name.starts_with(prefix)&&name.ends_with(suffix),"Invalid qualified logical path","unsafe_path");
}
fs::path extended(const fs::path& p) {
    auto s=p.native();std::replace(s.begin(),s.end(),L'/',L'\\');
    if(s.starts_with(L"\\\\"))return fs::path(L"\\\\?\\UNC\\"+s.substr(2));
    return fs::path(L"\\\\?\\"+s);
}
fs::path checked_path(const fs::path& path,bool directory) {
    require(!path.empty(),"Empty physical path","unsafe_path");
    auto absolute=fs::absolute(path);
    const auto text=absolute.native();
    require(!text.starts_with(L"\\\\?\\")&&!text.starts_with(L"\\\\.\\")&&text.find(L'\0')==std::wstring::npos,
        "Device namespace not admitted","unsafe_path");
    fs::path current;
    for(const auto& component:absolute) {
        require(component!=L"."&&component!=L"..","Dot components in physical path","unsafe_path");
        current/=component;
        if(current==absolute.root_name()||(absolute.root_name().native().starts_with(L"\\\\")&&current==absolute.root_path()))continue;
        if(current!=absolute.root_path())(void)normalize_logical_path(path_to_utf8(component));
        const auto attrs=GetFileAttributesW(extended(current).c_str());
        if(attrs==INVALID_FILE_ATTRIBUTES)
        throw Error("io_error",std::string("Physical path does not exist: ")+path_to_utf8(current));
        require(!(attrs&FILE_ATTRIBUTE_REPARSE_POINT),"Reparse input/output component","unsafe_path");
    }
    auto attrs=GetFileAttributesW(extended(absolute).c_str());
    require(bool(attrs&FILE_ATTRIBUTE_DIRECTORY)==directory,"Unexpected physical path kind","unsafe_path");
    return absolute;
}
struct Handle {
    HANDLE h{INVALID_HANDLE_VALUE};
    explicit Handle(HANDLE value):h(value){}
    ~Handle(){if(h!=INVALID_HANDLE_VALUE)CloseHandle(h);}
    Handle(const Handle&)=delete;
    void close(){if(h!=INVALID_HANDLE_VALUE){auto v=h;h=INVALID_HANDLE_VALUE;require(CloseHandle(v)!=0,"File close failed","io_error");}}
};
fs::path opened_path(HANDLE handle) {
    DWORD count=GetFinalPathNameByHandleW(handle,nullptr,0,FILE_NAME_NORMALIZED|VOLUME_NAME_DOS);
    require(count>0,"Cannot identify opened file","io_error");std::wstring text(count,L'\0');
    const auto n=GetFinalPathNameByHandleW(handle,text.data(),count,FILE_NAME_NORMALIZED|VOLUME_NAME_DOS);
    require(n>0&&n<count,"Cannot identify opened file","io_error");text.resize(n);
    if(text.starts_with(L"\\\\?\\UNC\\"))text=L"\\\\"+text.substr(8);
    else if(text.starts_with(L"\\\\?\\"))text=text.substr(4);
    return fs::path(text);
}
void crypto(NTSTATUS s){require(s>=0,"BCrypt streaming hash failed","io_error");}
class Hash {
    BCRYPT_ALG_HANDLE algorithm_{};BCRYPT_HASH_HANDLE hash_{};std::vector<uint8_t> object_;
public:
    Hash(){
        crypto(BCryptOpenAlgorithmProvider(&algorithm_,BCRYPT_SHA256_ALGORITHM,nullptr,0));
        try{DWORD n{},got{};crypto(BCryptGetProperty(algorithm_,BCRYPT_OBJECT_LENGTH,reinterpret_cast<PUCHAR>(&n),sizeof(n),&got,0));
            object_.resize(n);crypto(BCryptCreateHash(algorithm_,&hash_,object_.data(),n,nullptr,0,0));
        }catch(...){BCryptCloseAlgorithmProvider(algorithm_,0);throw;}
    }
    ~Hash(){if(hash_)BCryptDestroyHash(hash_);if(algorithm_)BCryptCloseAlgorithmProvider(algorithm_,0);}
    void update(std::span<const uint8_t> data){
        while(!data.empty()){auto n=static_cast<ULONG>(std::min<size_t>(data.size(),1024*1024));
            crypto(BCryptHashData(hash_,const_cast<PUCHAR>(data.data()),n,0));data=data.subspan(n);}
    }
    std::string finish(){std::array<uint8_t,32> digest{};crypto(BCryptFinishHash(hash_,digest.data(),32,0));
        std::string s;constexpr char hex[]="0123456789abcdef";for(auto b:digest){s+=hex[b>>4];s+=hex[b&15];}return s;}
};
struct Budget {uint64_t limit{},observed{};bool caller{};};
using Budgets=std::map<std::string,Budget,std::less<>>;
Budgets budgets(const ScenePackageLimits& l,const std::vector<std::string>& origins) {
    Budgets out{{"models",{l.scene.max_models}},{"instances",{l.scene.max_instances}},{"draws",{l.scene.max_draws}},
        {"object_surfaces",{l.scene.object_limits.max_surfaces}},{"source_file_bytes",{l.max_source_file_bytes}},
        {"unique_input_bytes",{l.scene.max_unique_input_bytes}},{"object_input_bytes",{l.scene.object_limits.max_input_bytes}},
        {"geometry_bytes",{l.scene.max_unique_geometry_bytes}},{"object_geometry_bytes",{l.scene.object_limits.max_geometry_bytes}},
        {"textures",{l.max_textures}},{"decoded_texture_bytes",{l.max_decoded_texture_bytes}},
        {"decode_scratch_bytes",{l.max_decode_scratch_bytes}},{"manifest_bytes",{l.max_manifest_bytes}},
        {"output_bytes",{l.max_output_bytes}},{"working_set_estimate_bytes",{l.max_working_set_estimate_bytes}},
        {"working_set_headroom_bytes",{l.working_set_headroom_bytes}}};
    for(const auto& name:origins){auto it=out.find(name);require(it!=out.end()&&!it->second.caller,"Unknown/duplicate limit origin","invalid_arguments");it->second.caller=true;}
    for(const auto& [name,b]:out)require(b.limit>0&&b.limit<=exact_integer,"Limit outside positive exact JSON integer domain","invalid_arguments");
    return out;
}
void observe(Budgets& b,std::string_view name,uint64_t value) {
    auto& entry=b.at(std::string(name));
    if(value>entry.limit)throw Error("resource_limit","Scene package budget exceeded",CoreJson::Object{
        {"name",name},{"limit",entry.limit},{"origin",entry.caller?"caller":"default"},{"observed",entry.observed},{"requested",value}});
    entry.observed=std::max(entry.observed,value);
}
Json budget_json(const Budgets& b){auto a=Json::array();for(const auto& [n,v]:b)a.push_back(Json::Object{{"name",n},{"limit",v.limit},{"origin",v.caller?"caller":"default"},{"observed",v.observed}});return a;}
void put_u32(std::vector<uint8_t>& b,uint32_t v){for(unsigned i=0;i<4;++i)b.push_back(uint8_t(v>>(8*i)));}
void put_float(std::vector<uint8_t>& b,float f){finite(f);put_u32(b,std::bit_cast<uint32_t>(f));}
ScenePackageFilePin pin_open_file(HANDLE file,const fs::path& expected,uint64_t max_bytes) {
    BY_HANDLE_FILE_INFORMATION info{};
    require(GetFileInformationByHandle(file,&info)!=0&&!(info.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)),"Pinned file is not plain","unsafe_path");
    const auto actual=opened_path(file);
    require(path_is_within(actual,expected)&&path_is_within(expected,actual),"Opened file path changed","unsafe_path");
    const uint64_t size=(uint64_t(info.nFileSizeHigh)<<32)|info.nFileSizeLow;
    require(size<=max_bytes&&size<=exact_integer,"Pinned file exceeds budget","resource_limit");
    Hash hash;std::array<uint8_t,65536> chunk{};uint64_t read=0;
    while(read<size){DWORD got{},want=static_cast<DWORD>(std::min<uint64_t>(chunk.size(),size-read));
        require(ReadFile(file,chunk.data(),want,&got,nullptr)&&got==want,"Short pinned file read","io_error");hash.update(std::span(chunk.data(),got));read+=got;}
    return {actual,size,hash.finish()};
}
class Writer {
    fs::path path_;Handle file_;Hash hash_;uint64_t size_{};
public:
    explicit Writer(const fs::path& path):path_(path),file_(CreateFileW(extended(path).c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,CREATE_NEW,
                                                                      FILE_ATTRIBUTE_NORMAL|FILE_FLAG_OPEN_REPARSE_POINT,nullptr)){
        require(file_.h!=INVALID_HANDLE_VALUE,"Cannot exclusively create payload","io_error");}
    void append(std::span<const uint8_t> data){hash_.update(data);size_=add(size_,data.size());while(!data.empty()){
        const auto n=static_cast<DWORD>(std::min<size_t>(data.size(),1024*1024));DWORD wrote{};
        require(WriteFile(file_.h,data.data(),n,&wrote,nullptr)&&wrote==n,"Payload write failed","io_error");data=data.subspan(n);}}
    ScenePackageFilePin finish(){
        {
            export_profile::Scope phase(export_profile::Phase::write_flush);
            require(FlushFileBuffers(file_.h)!=0,"Payload flush failed","io_error");
        }
        export_profile::Scope phase(export_profile::Phase::write_readback);
        require(SetFilePointerEx(file_.h,LARGE_INTEGER{},nullptr,FILE_BEGIN)!=0,"Cannot rewind payload for readback","io_error");
        // Keep exclusive ownership from create through flush and byte proof.
        // Still check the path and digest; never reopen a replaceable name.
        const auto h=hash_.finish();auto actual=pin_open_file(file_.h,checked_path(path_,false),size_);
        require(actual.bytes==size_&&actual.sha256==h,"Payload readback differs from written bytes","io_error");
        file_.close();return actual;
    }
};
struct TextureRow {
    const DdsTexture* texture{};bool mask{};uint32_t kind{};std::string id,source;
    uint32_t channels{};std::string format,domain,image;
    uint64_t payload_bytes{};
};
struct PlannedFile {std::string id,path;uint64_t bytes;};
class Package {
public:
    const LitExportScene& loaded;const ScenePackageContext& context;const ScenePackageLimits& limits;
    LitExportView view;Budgets meter;Json sources=Json::array(),assets=Json::array(),models=Json::array(),surfaces=Json::array();
    Json instances=Json::array(),draws=Json::array(),textures=Json::array(),files=Json::array();
    std::vector<fs::path> protected_paths;
    std::vector<TextureRow> texture_rows;
    std::vector<PlannedFile> planned_files;
    std::map<std::tuple<std::string,fs::path,uint64_t,std::string>,std::string> source_ids;
    std::map<std::tuple<fs::path,uint64_t,std::string>,ScenePackageFilePin> physical;
    std::map<std::tuple<fs::path,uint64_t,std::string,bool,uint32_t,std::string,std::optional<uint32_t>>,size_t> texture_ids;
    std::set<const FileData*> verified_texture_bytes; // borrowed from scene-owned immutable bindings
    uint64_t geometry_bytes{},texture_bytes{},vertices{},indices{},surface_count{},file_count{},input_bytes{},max_input{};
    Package(const LitExportScene& l,const ScenePackageContext& c,const ScenePackageLimits& caps):loaded(l),context(c),limits(caps),view([&]{
        export_profile::Scope phase(export_profile::Phase::export_view);
        return make_lit_export_view(l);
    }()),meter(budgets(caps,c.caller_limit_names)){}
    std::string source(const SourceFile& s) {
        require(s.size>0&&s.size<=exact_integer,"Missing source byte identity");hash_string(s.sha256);
        require(!s.physical_path.empty()&&s.physical_path.is_absolute(),"Source lacks absolute physical identity","unsafe_path");
        require(normalize_logical_path(s.logical_path)==s.logical_path,"Source logical path not canonical","unsafe_path");
        const auto pk=std::make_tuple(s.physical_path,s.size,s.sha256);
        if(!physical.contains(pk)) {
            observe(meter,"source_file_bytes",std::max(max_input,s.size));
            observe(meter,"unique_input_bytes",add(input_bytes,s.size));
            export_profile::Scope phase(export_profile::Phase::source_pin);
            auto pin=pin_scene_package_file(s.physical_path,limits.max_source_file_bytes);
            require(pin.bytes==s.size&&pin.sha256==s.sha256,"Source changed since typed acquisition","source_changed");
            require(path_is_within(pin.path,s.physical_path)&&path_is_within(s.physical_path,pin.path),"Source opened identity changed","source_changed");
            physical.emplace(pk,pin);input_bytes=add(input_bytes,s.size);max_input=std::max(max_input,s.size);
            observe(meter,"unique_input_bytes",input_bytes);observe(meter,"source_file_bytes",max_input);protected_paths.push_back(pin.path);
        }
        const auto key=std::make_tuple(s.logical_path,s.physical_path,s.size,s.sha256);
        if(auto it=source_ids.find(key);it!=source_ids.end())return it->second;
        const auto& cdb=loaded.cdb_source;
        const bool is_cdb=s.physical_path==cdb.physical_path&&s.sha256==cdb.sha256&&s.size==cdb.size;
        require(is_cdb||path_is_within(s.physical_path,context.frozen_root),"Source outside qualified frozen root","unsafe_path");
        const auto id="src"+std::to_string(source_ids.size());source_ids.emplace(key,id);
        sources.push_back(Json::Object{{"source_id",id},{"origin",is_cdb?"explicit-cdb":"frozen-root"},
            {"logical_path",s.logical_path},{"physical_path",path_to_utf8(s.physical_path)},{"bytes",s.size},{"sha256",s.sha256}});return id;
    }
    std::string texture(const std::shared_ptr<const DdsTexture>& t,const std::string& path,bool mask,uint32_t kind,
                        std::optional<uint32_t> cube_face={}) {
        require(t&&t->file,"Declared texture lacks immutable bytes","invalid_lit_binding");logical(path,"textures/",".dds");
        require(t->file->source.logical_path==path&&t->file->source.size==t->file->bytes.size(),
            "Texture source/retained bytes mismatch","invalid_lit_binding");
        if(verified_texture_bytes.emplace(t->file.get()).second) {
            export_profile::Scope phase(export_profile::Phase::texture_verify);
            require(sha256(t->file->bytes)==t->file->source.sha256,"Texture source/retained bytes mismatch","invalid_lit_binding");
        }
        require(mask?kind<=uint32_t(ScalarMaskPurpose::decal_opacity):kind<5,"Unknown texture role/purpose","invalid_lit_binding");
        const auto src=source(t->file->source);const auto& s=t->file->source;
        // Keep logical aliases as separate rows so every binding still resolves
        // to its own SourceFile.logical_path; the physical/qualifier key remains.
        const auto key=std::make_tuple(s.physical_path,s.size,s.sha256,mask,kind,path,cube_face);
        if(auto it=texture_ids.find(key);it!=texture_ids.end())return texture_rows[it->second].id;
        observe(meter,"textures",add(texture_rows.size(),1));
        TextureRow row;row.texture=t.get();row.mask=mask;row.kind=kind;row.source=src;row.id="t"+std::to_string(texture_rows.size());
        const bool color=!mask&&kind==0,normal=!mask&&kind==1;
        row.channels=color?4:normal?2:1;row.domain=color?"linear-rgba":normal?"signed-tangent-xy":"linear-r";
        switch(t->format){case TextureFormat::Bc1:row.format="BC1";break;case TextureFormat::Bc2:row.format="BC2";break;
            case TextureFormat::Bc3:row.format="BC3";break;case TextureFormat::Rgba8:row.format="RGBA8";break;
            case TextureFormat::Bc4Unorm:row.format="BC4_UNORM";break;case TextureFormat::Bc5Snorm:row.format="BC5_SNORM";break;
            case TextureFormat::Bc6h:row.format="BC6H";break;case TextureFormat::Bc7:row.format="BC7";break;
            default:require(false,"Unknown DDS format","unsupported_format");}
        const bool colour_family=t->format==TextureFormat::Bc1||t->format==TextureFormat::Bc2||t->format==TextureFormat::Bc3||
            t->format==TextureFormat::Bc6h||t->format==TextureFormat::Bc7||t->format==TextureFormat::Rgba8;
        require(color?colour_family:normal?t->format==TextureFormat::Bc5Snorm:t->format==TextureFormat::Bc4Unorm,
            "DDS qualifier/format mismatch","invalid_lit_binding");
        // Legacy FourCC headers carry no DXGI code; a DX10 extension must carry the
        // code the reader classified. Either way the declared tag must match.
        require((t->header_bytes==128&&t->dxgi_format==0&&!t->srgb_tagged)||
            (t->header_bytes==148&&t->dxgi_format!=0),"DDS header identity mismatch","invalid_lit_binding");
        require(t->width&&t->height&&t->width<=16384&&t->height<=16384&&!t->mips.empty(),"Invalid DDS dimensions/mips");
        // The payload is the authored source slice, never a decoded copy: the
        // consumer uploads it in its GPU format, so package bytes track the
        // shipped texture instead of a four-byte-per-channel expansion.
        // image_format names the exact consumer format for that source format.
        switch(t->format) {
            case TextureFormat::Bc1:row.image="DXT1";break;
            case TextureFormat::Bc2:row.image="DXT3";break;
            case TextureFormat::Bc3:row.image="DXT5";break;
            case TextureFormat::Rgba8:row.image="RGBA8";break;
            case TextureFormat::Bc4Unorm:row.image="RGTC_R";break;
            case TextureFormat::Bc5Snorm:row.image="RGTC_RG";break;
            case TextureFormat::Bc6h:row.image="BPTC_RGBFU";break;
            case TextureFormat::Bc7:row.image="BPTC_RGBA";break;
            default:require(false,"Unknown DDS format","unsupported_format");
        }
        uint32_t full=1;for(auto d=std::max(t->width,t->height);d>1;d/=2)++full;
        // A contiguous prefix of the original chain is admissible: game DDS files
        // legitimately declare a truncated tail (this asset stops at 2x2), and the
        // per-level source-offset/EOF checks below still prove byte coverage. A
        // missing tail level is never synthesized.
        require(t->mips.size()==1||t->mips.size()<=full,
            "Mip chain is not a contiguous prefix of the original mip chain","unsupported_mip_chain");
        uint64_t end=t->header_bytes,slice_end=s.size;uint32_t w=t->width,h=t->height;
        if(cube_face) {
            require(*cube_face<6&&color&&t->cube_or_volume&&t->format==TextureFormat::Bc3&&w==h&&
                    end==128&&s.size>end&&(s.size-end)%6==0,"Invalid TES5 environment cube","invalid_lit_binding");
            const auto face_bytes=(s.size-end)/6;
            end=add(end,mul(*cube_face,face_bytes));slice_end=add(end,face_bytes);
        }
        for(const auto& m:t->mips) {
            const uint64_t block=t->format==TextureFormat::Rgba8?0:(t->format==TextureFormat::Bc1||t->format==TextureFormat::Bc4Unorm?8:16);
            const auto pitch=block?mul((uint64_t(w)+3)/4,block):mul(w,4),n=mul(pitch,block?(uint64_t(h)+3)/4:h);
            require(m.width==w&&m.height==h&&m.offset==end&&m.row_pitch==pitch&&m.size_bytes==n,"DDS source mip layout mismatch");
            end=add(end,n);require(end<=s.size,"DDS source range exceeds bytes");
            // The writer copies slices and never decodes, but this budget is the
            // consumer's independently recomputable per-level unpack figure, so it
            // keeps the same arithmetic on both sides.
            observe(meter,"decode_scratch_bytes",mul(mul(w,row.channels),4));
            row.payload_bytes=add(row.payload_bytes,n);w=std::max(1u,w/2);h=std::max(1u,h/2);
        }
        require(end==slice_end,"DDS mip chain does not end at the declared source boundary");
        texture_bytes=add(texture_bytes,row.payload_bytes);observe(meter,"decoded_texture_bytes",texture_bytes);
        texture_ids.emplace(key,texture_rows.size());texture_rows.push_back(row);return row.id;
    }
    Json binding(const LitBinding& b,const std::shared_ptr<const DdsTexture>& t,size_t role) {
        for(float f:b.constant)finite(f);std::string kind;Json ref;
        if(b.kind==LitBindingKind::texture){kind="texture";ref=texture(t,b.logical_path,false,static_cast<uint32_t>(role));}
        else {
            require(!t&&b.logical_path.empty(),"Fileless binding has source","invalid_lit_binding");
            require(b.kind==LitBindingKind::authored_constant||b.kind==LitBindingKind::reference_default,"Unknown binding kind","invalid_lit_binding");
            require(role!=0||b.kind==LitBindingKind::authored_constant,"Color cannot use reference-default","invalid_lit_binding");
            kind=b.kind==LitBindingKind::authored_constant?"authored_constant":"reference_default";
            if(role==0)for(float f:b.constant)unit(f);
            else if(role==1){for(size_t i=0;i<3;++i)require(b.constant[i]>=-1&&b.constant[i]<=1,"Normal constant is not signed","invalid_lit_binding");}
            else unit(b.constant[0]);
        }
        return Json::Object{{"role",roles[role]},{"kind",kind},{"logical_path",b.logical_path},{"constant",floats(b.constant)},{"texture_id",ref}};
    }
    Json transform(const LitColorTransform& t) {
        require(uint32_t(t.operation)<=2,"Unknown color operation","invalid_lit_binding");for(float f:t.linear_tint)unit(f);
        return Json::Object{{"operation",uint32_t(t.operation)},{"linear_tint",floats(t.linear_tint)}};
    }
    void uv_math(const LitExportSurfaceView& s,PbrUvSet coordinates,Vec2 scale,Vec2 offset) {
        vec(scale);vec(offset);const auto& uv2=s.retained->streams->uv2;
        require(coordinates==PbrUvSet::first||coordinates==PbrUvSet::second,"Unknown UV coordinates","invalid_lit_binding");
        if(coordinates==PbrUvSet::second)require(uv2.size()==s.surface->vertices.size(),"Selected UV2 is absent","invalid_lit_binding");
        for(size_t i=0;i<s.surface->vertices.size();++i){const auto uv=coordinates==PbrUvSet::second?uv2[i]:s.surface->vertices[i].uv;
            for(double v:{double(uv.x)*scale.x,double(uv.y)*scale.y,double(uv.x)*scale.x+offset.x,double(uv.y)*scale.y+offset.y})
                require(std::isfinite(v)&&std::abs(v)<=std::numeric_limits<float>::max(),"UV arithmetic overflow","invalid_lit_binding");}
    }
    Json uv(const PbrUvProjection& p,const LitExportSurfaceView& s) {
        require(p.source_channel<=3&&uint32_t(p.coordinates)==(p.source_channel>1?1u:0u)&&uint32_t(p.address)<=1,"Invalid UV owner","invalid_lit_binding");
        uv_math(s,p.coordinates,p.scale,p.offset);return Json::Object{{"source_channel",p.source_channel},{"coordinates",uint32_t(p.coordinates)},
            {"scale",vec(p.scale)},{"offset",vec(p.offset)},{"address",uint32_t(p.address)}};
    }
    Json mask(const ScalarMaskInputs& m,ScalarMaskPurpose purpose,const LitExportSurfaceView& s) {
        const auto& p=m.projection;require(p.purpose==purpose,"Mask purposes swapped","invalid_lit_binding");unit(p.linear_r);
        std::string kind;Json ref;
        if(p.kind==ScalarMaskKind::texture){kind="texture";ref=texture(m.texture,p.logical_path,true,uint32_t(purpose));}
        else{require(!m.texture&&p.logical_path.empty(),"Fileless mask has source","invalid_lit_binding");
            require(p.kind==ScalarMaskKind::authored_constant||(p.kind==ScalarMaskKind::reference_one&&p.linear_r==1),"Invalid scalar mask kind/value","invalid_lit_binding");
            kind=p.kind==ScalarMaskKind::authored_constant?"authored_constant":"reference_one";}
        return Json::Object{{"purpose",purpose==ScalarMaskPurpose::blender?"blender":"global_detail"},{"kind",kind},{"logical_path",p.logical_path},
            {"linear_r",p.linear_r},{"texture_id",ref},{"uv",uv(p.uv,s)}};
    }
    Json material(const LitExportSurfaceView& s) {
        const auto& m=s.surface->material;const auto& i=*s.inputs;
        // The v1 draw arm is opaque with an authored cutout mask: alpha and two-sided
        // state are projected instead of refused (the asset evidence names the
        // degradation). A surface that cannot be depth-composited at all stays fatal.
        require(m.z_test&&(m.preview_alpha_blend?
            !i.two_layer&&m.alpha_blend&&!m.alpha_test&&!m.z_write:m.z_write),
            "Raster outside package depth/blend domain","unsupported_feature");
        Json raster=Json::Object{{"alpha",m.alpha},{"alpha_blend",m.alpha_blend},{"alpha_test",m.alpha_test},{"two_sided",m.two_sided},{"z_test",m.z_test},{"z_write",m.z_write}};
        // Only an authored reference travels; consumers keep their legacy threshold for
        // every material that never declared one (that is the accepted TES5 behaviour).
        if(m.alpha_test_ref_authored) raster["alpha_test_ref"]=static_cast<int>(m.alpha_test_ref);
        if(m.preview_alpha_blend) {
            unit(m.alpha);raster["blend_mode"]="alpha_blend";raster["opacity"]=m.alpha;
            if(m.tes5_dynamic_decal&&(context.game=="skyrim-se-classic"||context.game=="skyrim-ng"))
                raster["decal"]="color";
        }
        if(!i.two_layer) {
            require(!i.surface_streams,"Legacy single cannot carry streams","invalid_lit_binding");
            const auto& p=i.material;unit(p.normal_strength);auto bindings=Json::array();
            if(const auto& decal=p.decal) {
                require(context.game=="starfield"&&m.preview_alpha_blend&&m.alpha==decal->overall_alpha,
                        "Decal requires a single-layer Starfield blend","invalid_lit_binding");
                raster["decal"]=decal->normal_only()?"normal":"color";
                raster["decal_write_mask"]=decal->write_mask;
                if(!decal->opacity_path.empty())raster["decal_opacity"]=texture(i.decal_opacity,
                    decal->opacity_path,true,uint32_t(ScalarMaskPurpose::decal_opacity));
            }
            for(size_t r=0;r<5;++r)bindings.push_back(binding(p.bindings[r],i.textures[r],r));
            require(source(p.base.source)==source(m.source),"Legacy material/source mismatch","invalid_lit_binding");
            uv_math(s,PbrUvSet::first,p.base.uv_scale,p.base.uv_offset);
            Json result=Json::Object{{"kind","single-layer-v1"},{"raster",raster},{"bindings",bindings},{"normal_strength",p.normal_strength},
                {"color_transform",transform(p.color_transform)},{"vertex_color_affects_material",s.surface->vertex_rgb},
                {"uv",Json::Object{{"coordinates",0},{"scale",vec(p.base.uv_scale)},{"offset",vec(p.base.uv_offset)},{"wrap_u",p.base.wrap_u},{"wrap_v",p.base.wrap_v}}}};
            if(s.surface->vertex_rgb||s.surface->vertex_alpha) {
                require(context.game!="starfield"&&s.retained->color_count==s.surface->vertices.size(),
                        "NIF modulation requires a complete colour stream","invalid_lit_binding");
                if(s.surface->vertex_alpha)result["vertex_alpha_affects_material"]=true;
            }
            if(const auto& face=s.surface->facegen) {
                require(context.game=="fallout4"&&face->texture&&face->texture->file,
                        "FaceGen modulation requires an FO4 color page","invalid_lit_binding");
                const auto& path=face->texture->file->source.logical_path;
                Json layer=Json::Object{{"texture",texture(face->texture,path,false,0)},{"logical_path",path}};
                if(face->hair_index) {unit(*face->hair_index);layer["hair_index"]=*face->hair_index;}
                result["facegen"]=std::move(layer);
            }
            if(const auto& e=m.emissive) {
                for(float value:{e->color.x,e->color.y,e->color.z,e->multiplier})
                    require(std::isfinite(value)&&value>=0,"Invalid emissive parameter","invalid_lit_binding");
                Json emitted=Json::Object{{"color",Json::Array{e->color.x,e->color.y,e->color.z}},{"multiplier",e->multiplier}};
                if(!e->logical_texture.empty())emitted["texture"]=texture(s.surface->emissive_texture,e->logical_texture,false,0);
                else require(!s.surface->emissive_texture,"Unexpected emissive texture","invalid_lit_binding");
                result["emissive"]=std::move(emitted);
            }
            if(const auto& lut=s.surface->fo4_palette_texture) {
                require(context.game=="fallout4"&&m.fo4_palette&&s.surface->diffuse,"Unexpected FO4 lookup table","invalid_lit_binding");
                const auto& pmap=*m.fo4_palette;
                unit(pmap.row);
                result["fo4_palette"]=Json::Object{{"texture",texture(lut,pmap.logical_texture,false,0)},
                    {"row",pmap.row},{"alpha",pmap.alpha},{"bgra",lut->swizzled}};
            }
            if(const auto& env=m.tes5_environment) {
                const auto& cube=s.surface->environment_cube;
                require(cube&&m.tes5_specular&&std::isfinite(env->scale)&&env->scale>=0,
                        "Unqualified TES5 environment binding","invalid_lit_binding");
                auto faces=Json::array();
                for(uint32_t face=0;face<cube->size();++face) {
                    const auto& t=(*cube)[face];
                    require(t&&t->file==cube->front()->file&&t->width==cube->front()->width&&t->mips.size()==cube->front()->mips.size(),
                            "TES5 environment faces must share one DDS and mip layout","invalid_lit_binding");
                    faces.push_back(texture(t,env->logical_texture,false,0,face));
                }
                result["tes5_environment"]=Json::Object{{"faces",std::move(faces)},{"scale",env->scale},
                    {"specular_enabled",env->specular_enabled}};
                if(const auto& page=s.surface->environment_mask) {
                    require((env->mask_slot==1||env->mask_slot==5)&&!page->cube_or_volume&&!page->unknown_caps&&
                            page->header_bytes==128&&page->format==TextureFormat::Bc3,
                            "Unqualified TES5 environment mask","invalid_lit_binding");
                    result["tes5_environment"]["mask"]=Json::Object{{"texture",texture(page,env->mask_path,false,0)},
                        {"slot",env->mask_slot},{"channel",env->mask_slot==5?"r":"a"}};
                }
            } else require(!s.surface->environment_cube&&!s.surface->environment_mask,
                           "Unexpected TES5 environment texture","invalid_lit_binding");
            if(const auto& h=m.tes5_specular) {
                require(context.game=="skyrim-se-classic"||context.game=="skyrim-ng",
                        "TES5 specular source on non-TES5 material","invalid_lit_binding");
                require(h->shader_block!=UINT32_MAX&&m.source.size>=20&&h->source_offset<=m.source.size-20,
                        "TES5 specular source span outside NIF","invalid_lit_binding");
                for(float value:{h->glossiness,h->strength,h->color.x,h->color.y,h->color.z})finite(value);
                result["tes5_specular"]=Json::Object{{"glossiness",h->glossiness},{"specularStrength",h->strength},
                    {"specularColor",Json::Array{h->color.x,h->color.y,h->color.z}},
                    {"source",Json::Object{{"kind","BSLightingShaderProperty"},{"block",h->shader_block},{"offset",h->source_offset}}}};
            }
            return result;
        }
        const auto& p=*i.two_layer;auto layers=Json::array();
        auto layer_json=[&](const PbrLayerInputs& layer) {
            const auto& l=layer.projection;unit(l.normal_strength);auto bindings=Json::array();
            for(size_t r=0;r<5;++r)bindings.push_back(binding(l.bindings[r],layer.textures[r],r));
            return Json::Object{{"bindings",bindings},{"uv",uv(l.uv,s)},{"normal_strength",l.normal_strength},{"color_transform",transform(l.color_transform)}};
        };
        for(const auto& layer:p.layers)layers.push_back(layer_json(layer));
        auto blender_json=[&](const PositionContrastProjection& b) {
            unit(b.position);unit(b.effective_contrast_uniform);unit(b.mask_intensity);
            require(uint32_t(b.vertex_channel)<=3&&uint32_t(b.normal_mode)<=1,"Unknown blend mode/channel","invalid_lit_binding");
            require(!b.use_vertex_mask||!s.retained->streams->rgba8.empty(),"Vertex mask selects absent RGBA","invalid_lit_binding");
            return Json::Object{{"position",b.position},{"effective_contrast_uniform",b.effective_contrast_uniform},{"mask_intensity",b.mask_intensity},
                {"vertex_channel",uint32_t(b.vertex_channel)},{"use_vertex_mask",b.use_vertex_mask},{"use_detail_mask",b.use_detail_mask},{"normal_mode",uint32_t(b.normal_mode)},
                {"channels",Json::Object{{"color",b.channels.color},{"normal",b.channels.normal},{"roughness",b.channels.roughness},{"metalness",b.channels.metalness},{"occlusion",b.channels.occlusion}}}};
        };
        Json blender=blender_json(p.blender);
        if(const auto& third=p.third_layer) {
            layers.push_back(layer_json(third->layer));
            return Json::Object{{"kind","fixed-opaque-n-layer-v1"},{"raster",raster},{"layers",layers},
                {"blends",Json::Array{
                    Json::Object{{"blender",blender},{"blender_mask",mask(p.blender_mask,ScalarMaskPurpose::blender,s)}},
                    Json::Object{{"blender",blender_json(third->blender)},{"blender_mask",mask(third->mask,ScalarMaskPurpose::blender,s)}}}},
                {"detail_mask",mask(p.detail_mask,ScalarMaskPurpose::global_detail,s)},{"detail_enabled",p.detail_enabled}};
        }
        return Json::Object{{"kind","fixed-opaque-two-layer-v1"},{"raster",raster},{"layers",layers},{"blender",blender},
            {"blender_mask",mask(p.blender_mask,ScalarMaskPurpose::blender,s)},{"detail_mask",mask(p.detail_mask,ScalarMaskPurpose::global_detail,s)},{"detail_enabled",p.detail_enabled}};
    }
    void prepare();
    void describe_payloads();
    uint64_t admit_manifest();
    std::string manifest_text();
    void emit(OwnedOutput&);
    Json document();
};
} // namespace package_detail

ScenePackageFilePin pin_scene_package_file(const std::filesystem::path& path,uint64_t max_bytes) {
    using namespace package_detail;auto p=checked_path(path,false);
    Handle file(CreateFileW(extended(p).c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_SEQUENTIAL_SCAN,nullptr));
    require(file.h!=INVALID_HANDLE_VALUE,"Cannot open pinned file","io_error");
    return pin_open_file(file.h,p,max_bytes);
}
void validate_scene_package_limits(const ScenePackageLimits& l) {
    using namespace package_detail;(void)budgets(l,{});validate_lit_object_limits(l.scene.object_limits);
    // A whole CELL is a roster: hundreds of distinct NIFs and thousands of
    // placements are a legitimate interior. The package stays bounded by its
    // geometry and texture budgets, which are what actually cost memory.
    require(l.scene.max_models>0&&l.scene.max_instances>0&&l.scene.max_draws>0,
        "Scene structural limit must be positive","invalid_arguments");
}
void validate_scene_package_destination(const std::filesystem::path& work_root,const std::filesystem::path& destination,
    std::span<const std::filesystem::path> protected_inputs) {
    using namespace package_detail;auto work=checked_path(work_root,true);auto dest=fs::absolute(destination);
    auto parent=checked_path(dest.parent_path(),true);dest=parent/dest.filename();
    require(work!=work.root_path()&&parent!=parent.root_path()&&dest!=work&&path_is_within(dest,work),"Output must be strictly within non-root owned work root","unsafe_path");
    (void)normalize_logical_path(path_to_utf8(dest.filename()));
    // Environment scratch paths are not an authorized owned work tree.
    for(const wchar_t* key:{L"TEMP",L"TMP"}){DWORD size=GetEnvironmentVariableW(key,nullptr,0);if(!size)continue;std::wstring value(size,L'\0');
        auto n=GetEnvironmentVariableW(key,value.data(),size);if(n&&n<size){value.resize(n);const auto temp=fs::absolute(value).lexically_normal();
            require(!path_is_within(work,temp),"System/process temp is not an owned work root","unsafe_path");}}
    for(const auto& p:protected_inputs){auto input=fs::absolute(p);require(!path_is_within(dest,input)&&!path_is_within(input,dest)&&!path_is_within(work,input),"Output/work root overlaps protected input","unsafe_path");}
    require(!fs::exists(dest),"Output already exists","output_exists");
}

namespace package_detail {
void Package::prepare() {
    export_profile::Scope phase(export_profile::Phase::package_prepare);
    validate_scene_package_limits(limits);identifier(context.dataset_id);
    require(context.revision>0&&context.revision<=exact_integer,"Invalid revision","invalid_arguments");
    hash_string(context.producer_executable_sha256);hash_string(context.producer_source_manifest_sha256);
    require(context.frozen_root.is_absolute(),"Frozen root identity must be absolute","unsafe_path");
    checked_path(context.frozen_root,true);protected_paths.push_back(context.frozen_root);
    const auto& scene=loaded.scene;
    observe(meter,"models",scene.models.size());observe(meter,"instances",scene.instances.size());observe(meter,"draws",scene.draw_sources.size());
    require(view.model_asset_indices.size()==scene.models.size()&&view.draws.size()==scene.draw_sources.size(),"Export view mapping is incomplete");
    for(const auto& s:scene.required_files)(void)source(s);
    // Only the starfield domain has a separate explicit material source; every
    // other adapter's surfaces carry their own NIF, so there is no CDB row or id.
    const auto cdb_id=loaded.explicit_cdb?source(loaded.cdb_source):std::string{};
    uint64_t object_input_peak=0,object_geometry_peak=0;
    for(size_t a=0;a<view.assets.size();++a) {
        const auto& av=view.assets[a];require(av.asset&&av.asset->export_retention,"Export retention missing","invalid_lit_binding");
        const auto& asset=*av.asset;const auto& retained=*asset.export_retention;
        require(asset.base.game==context.game&&retained.surfaces.size()==av.surfaces.size(),"Asset/retention domain mismatch");
        observe(meter,"object_surfaces",av.surfaces.size());
        logical(asset.base.nif.logical_path,"meshes/",".nif");const auto nif=source(asset.base.nif);
        std::set<std::tuple<fs::path,uint64_t,std::string>> object_sources;uint64_t object_input=0,object_geometry=0;
        for(const auto& s:asset.base.required_files){(void)source(s);if(object_sources.emplace(s.physical_path,s.size,s.sha256).second)object_input=add(object_input,s.size);}
        require(object_input==retained.input_bytes,"Retained object input counter mismatch");
        observe(meter,"object_input_bytes",object_input);object_input_peak=std::max(object_input_peak,object_input);
        auto surface_ids_json=Json::array();
        for(size_t j=0;j<av.surfaces.size();++j) {
            const auto& sv=av.surfaces[j];require(sv.surface&&sv.inputs&&sv.retained&&sv.retained->streams,"Missing complete typed export surface","invalid_lit_binding");
            const auto& s=*sv.surface;const auto& i=*sv.inputs;const auto& r=*sv.retained;const auto& streams=*r.streams;
            require(r.mesh_slot==0,"Only retained external mesh slot zero is supported","unsupported_feature");
            // Mesh-source qualification is domain-specific: starfield addresses an
            // external mesh file, the NIF-embedded adapters their own NIF.
            if(loaded.explicit_cdb)logical(r.mesh_source.logical_path,"geometries/",".mesh");
            else logical(r.mesh_source.logical_path,"meshes/",".nif");
            logical(r.logical_material,"materials/",".mat");
            const auto mesh=source(r.mesh_source),mat=source(s.material.source);
            // Starfield material data lives in the explicit CDB; every other
            // adapter's surface material is the same NIF that carries geometry.
            if(loaded.explicit_cdb)
                require(mat==(r.logical_material==starfield_unnamed_preview_material?nif:cdb_id),
                    "Surface material does not originate in its qualified NIF or CDB","invalid_lit_binding");
            else if(mat!=nif) {
                // Fallout 4 is the native adapter whose material is a separate local BGSM
                // resolved beside the NIF. That file is one of this asset's own required
                // sources, so accepting it keeps the package's "no foreign material"
                // invariant while the geometry source still has to be the NIF itself.
                bool local_material=false;
                for(const auto& f:asset.base.required_files)
                    if(source(f)==mat) {local_material=true;break;}
                require(local_material&&mesh==nif,
                    "Surface material/geometry does not originate in its own NIF","invalid_lit_binding");
            } else {
                require(mesh==nif,"Surface material/geometry does not originate in its own NIF","invalid_lit_binding");
            }
            const auto vc=s.vertices.size(),ic=s.indices.size();
            require(vc>0&&vc<=INT32_MAX&&ic>0&&ic<=INT32_MAX&&ic%3==0&&i.frames.size()==vc,"Invalid source geometry counts");
            require(r.uv1_count==vc&&r.uv2_count==streams.uv2.size()&&r.color_count==streams.rgba8.size(),"Wire retention counts disagree");
            require((streams.uv2.empty()||streams.uv2.size()==vc)&&(streams.rgba8.empty()||streams.rgba8.size()==vc),"Partial retained stream");
            if(i.two_layer)require(i.surface_streams==r.streams,"Two-layer stream ownership differs from retained stream","invalid_lit_binding");
            for(const auto& v:s.vertices){finite(v.position.x);finite(v.position.y);finite(v.position.z);vec(v.uv);}
            for(const auto& f:i.frames){for(float n:{f.normal.x,f.normal.y,f.normal.z,f.tangent.x,f.tangent.y,f.tangent.z,f.handedness})finite(n);
                const double x=double(f.normal.y)*f.tangent.z-double(f.normal.z)*f.tangent.y;
                const double y=double(f.normal.z)*f.tangent.x-double(f.normal.x)*f.tangent.z;
                const double z=double(f.normal.x)*f.tangent.y-double(f.normal.y)*f.tangent.x;
                require((x!=0||y!=0||z!=0)&&(f.handedness==1||f.handedness==-1),"Degenerate TBN/invalid handedness");}
            for(const auto& u:streams.uv2)vec(u);
            for(auto ix:s.indices)require(ix<vc&&ix<=INT32_MAX,"Index outside Godot/source range","index_out_of_range");
            const auto sid="s"+std::to_string(surface_count++);surface_ids_json.push_back(sid);
            Json geometry=Json::object();
            auto stream=[&](const char* name,uint64_t count,uint64_t stride){
                geometry[name]=Json::Object{{"file_id",count?Json(sid+"-"+name):Json(nullptr)},{"count",count},{"stride_bytes",stride}};
                object_geometry=add(object_geometry,mul(count,stride));};
            stream("vertices",vc,20);stream("frames",vc,28);stream("indices",ic,4);stream("rgba8",streams.rgba8.size(),4);stream("uv2",streams.uv2.size(),8);
            vertices=add(vertices,vc);indices=add(indices,ic);
            surfaces.push_back(Json::Object{{"surface_id",sid},{"asset_id","a"+std::to_string(a)},{"source_surface_index",j},
                {"geometry_block",s.block_index},{"mesh_slot",0},{"name",s.name},{"mesh_source_id",mesh},{"logical_material",r.logical_material},
                {"material_source_id",loaded.explicit_cdb?Json(mat):Json(nullptr)},{"source_world",matrix(s.world)},
                {"vertex_count",vc},{"index_count",ic},{"geometry",geometry},{"material",material(sv)}});
        }
        require(object_geometry==retained.geometry_bytes,"Retained object geometry counter mismatch");
        observe(meter,"object_geometry_bytes",object_geometry);object_geometry_peak=std::max(object_geometry_peak,object_geometry);
        geometry_bytes=add(geometry_bytes,object_geometry);observe(meter,"geometry_bytes",geometry_bytes);
        auto mi=std::find(view.model_asset_indices.begin(),view.model_asset_indices.end(),a);
        require(mi!=view.model_asset_indices.end(),"Unreachable export asset");const auto& spec=scene.models[mi-view.model_asset_indices.begin()].spec;
        require(spec.root_block!=UINT32_MAX,"Root sentinel is not a selection");
        auto asset_row=Json::Object{{"asset_id","a"+std::to_string(a)},{"nif_source_id",nif},
            {"cdb_source_id",loaded.explicit_cdb?Json(cdb_id):Json(nullptr)},
            {"root_block",spec.root_block},{"surface_ids",surface_ids_json}};
        if(!retained.original_member_blocks.empty()) {
            const auto& roster=retained.original_member_blocks;
            require(av.surfaces.size()==1&&std::is_sorted(roster.begin(),roster.end())&&
                std::adjacent_find(roster.begin(),roster.end())==roster.end()&&roster.back()!=UINT32_MAX,"Invalid original root member roster");
            const auto selected=av.surfaces.front().surface->block_index;
            require(std::binary_search(roster.begin(),roster.end(),selected),"Selected geometry is not in recorded roster");
            auto original=Json::array(),skipped=Json::array();
            for(auto member:roster){original.push_back(member);if(member!=selected)skipped.push_back(member);}
            asset_row["member_selection"]=Json::Object{{"mode","original-root-slot0-member"},{"original_count",roster.size()},
                {"exported_count",1},{"selected_block",selected},{"original_blocks",std::move(original)},{"skipped_blocks",std::move(skipped)}};
        }
        assets.push_back(std::move(asset_row));
    }
    require(input_bytes==scene.unique_input_bytes&&geometry_bytes==scene.unique_geometry_bytes,"Scene counters disagree with physical/retained data");
    require(object_input_peak==loaded.stats.max_object_input_bytes&&object_geometry_peak==loaded.stats.max_object_geometry_bytes&&max_input==loaded.stats.max_source_file_bytes,
        "Export load statistics disagree with source data");
    for(size_t m=0;m<scene.models.size();++m){require(view.model_asset_indices[m]<view.assets.size(),"Unknown shared asset index");
        models.push_back(Json::Object{{"model_id",scene.models[m].spec.id},{"asset_id","a"+std::to_string(view.model_asset_indices[m])}});}
    for(const auto& i:scene.instances)instances.push_back(Json::Object{{"instance_id",i.id},{"model_id",i.model_id},{"placement_source",matrix(i.transform)}});
    std::vector<uint64_t> first_surface;uint64_t first=0;for(const auto& a:view.assets){first_surface.push_back(first);first=add(first,a.surfaces.size());}
    for(size_t d=0;d<scene.draw_sources.size();++d){const auto& row=scene.draw_sources[d];const auto ai=view.model_asset_indices.at(row.model_index);
        draws.push_back(Json::Object{{"draw_id","d"+std::to_string(d)},{"model_id",scene.models.at(row.model_index).spec.id},
            {"instance_id",scene.instances.at(row.instance_index).id},{"surface_id","s"+std::to_string(first_surface.at(ai)+row.source_surface_index)},
            {"effective_world_source",matrix(view.draws[d].world)}});}
    observe(meter,"working_set_headroom_bytes",limits.working_set_headroom_bytes);
    auto estimate=add(add(input_bytes,mul(4,geometry_bytes)),mul(2,max_input));
    estimate=add(add(estimate,meter.at("decode_scratch_bytes").observed),add(mul(2,limits.max_manifest_bytes),limits.working_set_headroom_bytes));
    observe(meter,"working_set_estimate_bytes",std::max(estimate,loaded.stats.working_set_estimate_peak_bytes));
    observe(meter,"output_bytes",add(geometry_bytes,texture_bytes));
}

void Package::describe_payloads() {
    require(planned_files.empty()&&file_count==0,"Payload descriptors already prepared","internal_error");
    const std::string placeholder(64,'0');uint64_t total=0,flat=0;
    auto record=[&](std::string id,std::string path,uint64_t bytes){
        total=add(total,bytes);files.push_back(Json::Object{{"file_id",id},{"path",path},{"bytes",bytes},{"sha256",placeholder}});
        planned_files.push_back({std::move(id),std::move(path),bytes});};
    for(const auto& av:view.assets)for(const auto& sv:av.surfaces) {
        const auto sid="s"+std::to_string(flat++);const auto& s=*sv.surface;const auto& streams=*sv.retained->streams;
        auto stream=[&](const char* name,size_t count,uint64_t stride){if(count)record(sid+"-"+name,"geometry/"+sid+"."+name+".bin",mul(count,stride));};
        stream("vertices",s.vertices.size(),20);stream("frames",sv.inputs->frames.size(),28);
        stream("indices",s.indices.size(),4);stream("rgba8",streams.rgba8.size(),4);stream("uv2",streams.uv2.size(),8);
    }
    require(total==geometry_bytes,"Planned geometry byte total differs","internal_error");
    for(const auto& row:texture_rows) {
        const auto& t=*row.texture;auto mips=Json::array();uint64_t offset=0;uint32_t level=0;
        // Each mip descriptor stays the same five-value shape; `bytes` is now the
        // authored compressed slice (equal to source_bytes) and `sha256` covers
        // exactly those source bytes.
        const auto& bytes=t.file->bytes;
        for(const auto& mip:t.mips) {
            const auto texels=mul(mip.width,mip.height),size=mip.size_bytes;
            require(mip.offset+mip.size_bytes<=bytes.size(),"DDS source slice exceeds bytes");
            mips.push_back(Json::Object{{"level",level++},{"width",mip.width},{"height",mip.height},{"source_offset_bytes",mip.offset},
                {"source_row_pitch_bytes",mip.row_pitch},{"source_bytes",mip.size_bytes},{"offset_bytes",offset},{"texel_count",texels},
                {"bytes",size},{"sha256",sha256(std::span(bytes).subspan(mip.offset,mip.size_bytes))}});
            offset=add(offset,size);
        }
        require(offset==row.payload_bytes,"Planned mip bytes differ from admission","internal_error");
        const auto fid="tex-"+row.id;record(fid,"textures/"+row.id+".bc",offset);
        textures.push_back(Json::Object{{"texture_id",row.id},{"source_id",row.source},
            {"qualifier",Json::Object{{"kind",row.mask?"scalar-mask":"lit-role"},{"value",row.mask?(row.kind==0?"blender":row.kind==1?"global_detail":"decal_opacity"):roles[row.kind]}}},
            {"source_format",row.format},{"srgb_tagged",t.srgb_tagged},{"header_bytes",t.header_bytes},{"dxgi_format",t.dxgi_format},
            {"width",t.width},{"height",t.height},{"mip_count",t.mips.size()},{"domain",row.domain},{"image_format",row.image},
            {"channels",row.channels},{"file_id",fid},{"mips",std::move(mips)}});
    }
    require(total==add(geometry_bytes,texture_bytes),"Planned payload byte total differs","internal_error");file_count=planned_files.size();
}

std::string Package::manifest_text() {
    const auto payload=add(geometry_bytes,texture_bytes);
    observe(meter,"output_bytes",payload);const auto remaining=limits.max_output_bytes-payload;
    if(remaining<limits.max_manifest_bytes)
        return document().dump_bounded(remaining,"output_bytes",meter.at("output_bytes").caller,payload);
    return document().dump_bounded(limits.max_manifest_bytes,"manifest_bytes",meter.at("manifest_bytes").caller);
}
uint64_t Package::admit_manifest() {
    const auto payload=add(geometry_bytes,texture_bytes);
    for(unsigned iteration=0;iteration<8;++iteration) {
        const auto text=manifest_text();const auto size=uint64_t(text.size());
        if(meter.at("manifest_bytes").observed==size&&meter.at("output_bytes").observed==add(payload,size))return size;
        observe(meter,"manifest_bytes",size);observe(meter,"output_bytes",add(payload,size));
    }
    throw Error("internal_error","Preflight manifest size accounting failed to converge");
}

void Package::emit(OwnedOutput& output) {
    export_profile::Scope phase(export_profile::Phase::write);
#ifdef BGS_SCENE_PACKAGE_TEST_HOOKS
    package_test::emission_enter();
#endif
    fs::create_directory(output.staging_path()/"geometry");fs::create_directory(output.staging_path()/"textures");
    size_t file_cursor=0;
    auto record=[&](const std::string& id,const std::string& path,const ScenePackageFilePin& pin){
        const auto& planned=planned_files.at(file_cursor);
        require(planned.id==id&&planned.path==path&&planned.bytes==pin.bytes,"Written file differs from admitted descriptor","internal_error");
        hash_string(pin.sha256);files.at(file_cursor++)["sha256"]=pin.sha256;
#ifdef BGS_SCENE_PACKAGE_TEST_HOOKS
        package_test::payload_written(pin.bytes); // only after actual write + readback
#endif
    };
    uint64_t flat=0;
    for(const auto& av:view.assets)for(const auto& sv:av.surfaces) {
        const auto sid="s"+std::to_string(flat++);const auto& s=*sv.surface;const auto& frames=sv.inputs->frames;const auto& streams=*sv.retained->streams;
        auto write_stream=[&](const char* name,size_t count,uint64_t stride,auto encode){if(!count)return;
            const auto path="geometry/"+sid+"."+name+".bin";Writer writer(output.file_path(path));std::vector<uint8_t> chunk;chunk.reserve(8192);
            for(size_t n=0;n<count;++n){encode(chunk,n);if(chunk.size()>=4096){writer.append(chunk);chunk.clear();}}
            if(!chunk.empty())writer.append(chunk);const auto pin=writer.finish();
            require(pin.bytes==mul(count,stride),"Geometry write/readback layout mismatch","io_error");record(sid+"-"+name,path,pin);};
        write_stream("vertices",s.vertices.size(),20,[&](auto& b,size_t n){const auto& v=s.vertices[n];for(float f:{v.position.x,v.position.y,v.position.z,v.uv.x,v.uv.y})put_float(b,f);});
        write_stream("frames",frames.size(),28,[&](auto& b,size_t n){const auto& f=frames[n];for(float v:{f.normal.x,f.normal.y,f.normal.z,f.tangent.x,f.tangent.y,f.tangent.z,f.handedness})put_float(b,v);});
        write_stream("indices",s.indices.size(),4,[&](auto& b,size_t n){put_u32(b,s.indices[n]);});
        write_stream("rgba8",streams.rgba8.size(),4,[&](auto& b,size_t n){for(auto c:streams.rgba8[n])b.push_back(c);});
        write_stream("uv2",streams.uv2.size(),8,[&](auto& b,size_t n){put_float(b,streams.uv2[n].x);put_float(b,streams.uv2[n].y);});
    }
    size_t texture_cursor=0;
    for(const auto& row:texture_rows) {
        const auto& t=*row.texture;const auto path="textures/"+row.id+".bc";const auto fid="tex-"+row.id;
        // Authored source slices, copied verbatim: no decode, so the payload is
        // byte-identical to the shipped texture and the consumer uploads it in its
        // GPU format.
        Writer writer(output.file_path(path));uint64_t offset=0;uint32_t level=0;
        const auto& source_bytes=t.file->bytes;
        for(const auto& mip:t.mips) {
            const std::span<const uint8_t> slice=std::span(source_bytes).subspan(mip.offset,mip.size_bytes);
            writer.append(slice);
            export_profile::Scope phase(export_profile::Phase::texture_mip_hash);
            const auto digest=sha256(slice);hash_string(digest);
            textures.at(texture_cursor)["mips"].at(level++)["sha256"]=digest;
            offset=add(offset,slice.size());
        }
        require(offset==row.payload_bytes,"Written texture budget disagrees with admission");
        const auto pin=writer.finish();require(pin.bytes==offset,"Texture output byte mismatch");record(fid,path,pin);
        ++texture_cursor;
    }
    require(file_cursor==planned_files.size(),"Incomplete admitted file roster","internal_error");
}
Json Package::document() {
    const auto& scene=loaded.scene;
    Json counts=Json::Object{{"assets",view.assets.size()},{"models",scene.models.size()},{"surfaces",surface_count},
        {"instances",scene.instances.size()},{"draws",view.draws.size()},{"textures",texture_rows.size()},
        {"sources",source_ids.size()},{"files",file_count},{"vertices",vertices},{"indices",indices},
        {"geometry_bytes",geometry_bytes},{"texture_bytes",texture_bytes},{"payload_bytes",add(geometry_bytes,texture_bytes)}};
    if(context.has_cell_lights)counts["lights"]=context.lights.size();
    Json document=Json::Object{{"schema","bgs-scene-cpu-package/v1"},{"artifact_kind","native_export"},{"dataset_id",context.dataset_id},{"revision",context.revision},
        {"game",context.game},{"coordinate_contract","row-major-column-vector-root-once-source-v1"},
        {"producer",Json::Object{{"executable_sha256",context.producer_executable_sha256},{"source_manifest_sha256",context.producer_source_manifest_sha256}}},
        {"provider",Json::Object{{"scope","frozen-root"},{"root",path_to_utf8(context.frozen_root)}}},
        {"sources",sources},{"assets",assets},{"models",models},{"surfaces",surfaces},{"instances",instances},{"draws",draws},
        {"textures",textures},{"files",files},{"counts",counts},{"budgets",budget_json(meter)}};
    if(context.has_cell_lights) {
        // Light sources and the cell's authored lighting travel with the package so a
        // consumer does not re-read the plugin. Both tables stay game-neutral: radius in
        // native units, angles in degrees, colours 0..1.
        auto lights=Json::array();
        for(const auto& light:context.lights) {
            lights.push_back(Json::Object{{"id",light.id},{"formId",light.formId},{"base",light.base},
                {"kind",light.kind},
                {"position",Json::Array{light.position[0],light.position[1],light.position[2]}},
                {"rotationDegrees",Json::Array{light.rotationDegrees[0],light.rotationDegrees[1],light.rotationDegrees[2]}},
                {"scale",light.scale},{"radius",light.radius},
                {"color",Json::Array{light.color[0],light.color[1],light.color[2]}},
                {"flags",light.flags},
                {"flicker",Json::Object{{"period",light.flickerPeriod},
                    {"intensity",light.flickerIntensity},{"movement",light.flickerMovement}}}});
        }
        const auto& cell=context.cell_lighting;
        document["lights"]=std::move(lights);
        document["cell_lighting"]=Json::Object{
            {"cell",Json::Object{{"file",cell.file},{"formId",cell.formId},{"editorId",cell.editorId},
                {"interior",cell.interior}}},
            {"ambient",Json::Array{cell.ambient[0],cell.ambient[1],cell.ambient[2]}},
            {"directional",Json::Object{
                {"color",Json::Array{cell.directionalColor[0],cell.directionalColor[1],cell.directionalColor[2]}},
                {"rotationDegrees",Json::Array{cell.directionalRotation[0],cell.directionalRotation[1],cell.directionalRotation[2]}},
                {"fade",cell.directionalFade}}},
            {"fog",Json::Object{
                {"color",Json::Array{cell.fogColor[0],cell.fogColor[1],cell.fogColor[2]}},
                {"near",cell.fogNear},{"far",cell.fogFar},{"power",cell.fogPower}}},
            {"units",Json::Object{{"length","native game units"},{"angle","degrees"},{"color","0..1 authored"}}}};
    }
    return document;
}
} // namespace package_detail

ScenePackageReceipt write_scene_package(const LitExportScene& scene,const ScenePackageContext& context,
    const ScenePackageLimits& limits,const std::filesystem::path& destination,
    std::span<const std::filesystem::path> protected_inputs) {
    using namespace package_detail;
    validate_scene_package_limits(limits);Package package(scene,context,limits);package.prepare();package.describe_payloads();
    bool defer_admission=false;
#ifdef BGS_SCENE_PACKAGE_TEST_HOOKS
    // Test-only reconstruction of the reviewed defect. Not compiled in product.
    defer_admission=package_test::defer_admission_for_counterfactual();
#endif
    uint64_t admitted_manifest_bytes=0;
    if(!defer_admission) {
        export_profile::Scope phase(export_profile::Phase::manifest);
        admitted_manifest_bytes=package.admit_manifest();
    }
    auto protected_all=package.protected_paths;protected_all.insert(protected_all.end(),protected_inputs.begin(),protected_inputs.end());
#ifdef BGS_SCENE_PACKAGE_TEST_HOOKS
    package_test::staging_enter();
#endif
    OwnedOutput output(destination,protected_all);
    try {
        package.emit(output);
        if(defer_admission)admitted_manifest_bytes=package.admit_manifest();
        auto receipt=[&] {
            export_profile::Scope phase(export_profile::Phase::final_manifest);
            const auto text=package.manifest_text();
            require(text.size()==admitted_manifest_bytes,"Real hashes changed admitted manifest length","internal_error");
            Writer manifest(output.file_path("scene.json"));manifest.append(std::span(reinterpret_cast<const uint8_t*>(text.data()),text.size()));
            const auto pin=manifest.finish();auto document=package.document();
            // Json remains output-only; operator[] accesses our own builder, not parsed input.
            return ScenePackageReceipt{output.destination_path()/"scene.json",pin.bytes,pin.sha256,
                document["counts"].to_core(),budget_json(package.meter).to_core()};
        }();
        {export_profile::Scope phase(export_profile::Phase::publication);output.publish();}
        return receipt;
    }catch(const Error& original){auto ctx=original.context();try{output.cleanup();ctx["owned_staging_cleanup"]="complete";}
        catch(const std::exception& cleanup){ctx["owned_staging_residue"]=path_to_utf8(output.staging_path());ctx["cleanup_error"]=cleanup.what();}
        throw Error(original.code(),original.what(),std::move(ctx));
    }catch(const std::exception& original){CoreJson ctx=CoreJson::object();try{output.cleanup();ctx["owned_staging_cleanup"]="complete";}
        catch(const std::exception& cleanup){ctx["owned_staging_residue"]=path_to_utf8(output.staging_path());ctx["cleanup_error"]=cleanup.what();}
        throw Error("io_error",original.what(),std::move(ctx));}
}
} // namespace bgs::scene
