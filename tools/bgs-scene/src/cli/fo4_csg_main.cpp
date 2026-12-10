#include "bgs_scene/fo4_precombined.hpp"
#include <charconv>
#include <fstream>
#include <iostream>
#include <map>
#include <fcntl.h>
#include <io.h>

using namespace bgs::scene;
namespace {
constexpr std::string_view usage="read-range --input ABSOLUTE_CSG --filename-hash HEX8 --offset DECIMAL_PSG_OFFSET --length DECIMAL_BYTES";
constexpr std::string_view pre_usage="inspect-precombined --nif ABSOLUTE_NIF --input ABSOLUTE_CSG [--max-windows 1..16] [--max-psg-bytes 1..327680]";
Json envelope(std::string_view command,bool ok,Json data,Json error=nullptr){return Json::Object{{"command",command},{"ok",ok},{"data",std::move(data)},{"error",std::move(error)}};}
std::filesystem::path input_path(const std::string& s){
    const auto p=path_from_utf8(s);
    if(!p.is_absolute()||!std::filesystem::is_regular_file(p))throw Error("invalid_arguments","Expected an absolute path to a regular input file");
    return p;
}
uint64_t number(std::string_view s,int base,std::string_view field){
    uint64_t n{};const auto [end,err]=std::from_chars(s.data(),s.data()+s.size(),n,base);
    if(s.empty()||err!=std::errc{}||end!=s.data()+s.size())throw Error("invalid_arguments","Invalid numeric argument",Json::Object{{"field",field}});
    return n;
}
std::string render_hex(std::span<const uint8_t> b){
    constexpr std::string_view alphabet="0123456789abcdef";
    std::string s;s.reserve(b.size()*2);
    for(uint8_t v:b){s.push_back(alphabet[v>>4]);s.push_back(alphabet[v&15]);}return s;
}
}
int wmain(int argc,wchar_t** argv){
    _setmode(_fileno(stdout),_O_BINARY);
    const bool pre=argc>1&&std::wstring_view(argv[1])==L"inspect-precombined";
    const std::string_view command=pre?"inspect-precombined":"read-range";
    try{
        if(pre){
            if(argc<6||argc>10||argc%2)throw Error("invalid_arguments",std::string(pre_usage));
            std::map<std::wstring_view,std::string> input;
            for(int i=2;i<argc;i+=2){
                const std::wstring_view key=argv[i];
                if((key!=L"--nif"&&key!=L"--input"&&key!=L"--max-windows"&&key!=L"--max-psg-bytes")||
                    !input.emplace(key,wide_to_utf8(argv[i+1])).second)
                    throw Error("invalid_arguments","Expected each inspect-precombined option at most once");
            }
            if(!input.contains(L"--nif")||!input.contains(L"--input"))throw Error("invalid_arguments",std::string(pre_usage));
            Fo4PrecombinedBudget budget;
            if(auto i=input.find(L"--max-windows");i!=input.end())budget.max_windows=number(i->second,10,"--max-windows");
            if(auto i=input.find(L"--max-psg-bytes");i!=input.end())budget.max_psg_bytes=number(i->second,10,"--max-psg-bytes");
            budget.validate();
            const auto nif=input_path(input.at(L"--nif")),csg=input_path(input.at(L"--input"));
            FrozenRootProvider provider(nif.parent_path(),1024*1024);
            const auto file=provider.read(path_to_utf8(nif.filename()));
            std::ifstream stream(csg,std::ios::binary);if(!stream)throw Error("io_error","Could not open CSG for reading");
            auto data=inspect_fo4_precombined(*file,stream,csg,budget);
            auto serialized=envelope(command,true,std::move(data)).dump();
            if(serialized.size()>4*1024*1024)throw Error("resource_limit","Precombined JSON output exceeds 4 MiB");
            std::cout<<serialized<<'\n';return std::cout?0:2;
        }
        if(argc==2&&std::wstring_view(argv[1])==L"--help"){
            std::cout<<Json(Json::Object{{"usage",usage},{"max_range_bytes",fo4_csg_max_range},{"source","explicit read-only .csg input; hex on stdout"}}).dump()<<'\n';return 0;
        }
        if(argc!=10||std::wstring_view(argv[1])!=L"read-range")throw Error("invalid_arguments",std::string(usage));
        std::map<std::string,std::string,std::less<>> args;
        for(int i=2;i<argc;i+=2){
            auto key=wide_to_utf8(argv[i]);auto value=wide_to_utf8(argv[i+1]);
            if((key!="--input"&&key!="--filename-hash"&&key!="--offset"&&key!="--length")||value.empty()||!args.emplace(key,std::move(value)).second)
                throw Error("invalid_arguments","Expected each named option exactly once",Json::Object{{"option",key}});
        }
        const auto& hash_text=args.at("--filename-hash");
        if(hash_text.size()!=8)throw Error("invalid_arguments","Expected eight hexadecimal filename-hash digits");
        const auto hash=static_cast<uint32_t>(number(hash_text,16,"--filename-hash"));
        const auto offset=number(args.at("--offset"),10,"--offset"),length=number(args.at("--length"),10,"--length");
        const auto path=path_from_utf8(args.at("--input"));
        if(!path.is_absolute()||!std::filesystem::is_regular_file(path))throw Error("invalid_arguments","Expected an absolute path to a regular CSG file");
        std::ifstream input(path,std::ios::binary);if(!input)throw Error("io_error","Could not open the CSG input for reading");
        const auto r=read_fo4_csg_range(input,wide_to_utf8(path.filename().wstring()),hash,offset,length);
        auto blocks=Json::array();
        for(const auto& b:r.blocks)blocks.push_back(Json::Object{{"index",b.index},{"file_offset",b.file_offset},{"psg_offset",b.psg_offset},
            {"packed_bytes",b.packed_bytes},{"inflated_bytes",b.inflated_bytes},{"packed_sha256",b.packed_sha256},{"inflated_sha256",b.inflated_sha256}});
        auto d=Json::Object{{"schema","bgs-scene-fo4-csg-range/v1"},{"source_path",args.at("--input")},{"file_bytes",r.file_bytes},
            {"filename_hash_u32",r.filename_hash},{"object_count",r.object_count},{"chunk_count",r.chunk_count},{"psg_offset",r.psg_offset},
            {"range_bytes",r.bytes.size()},{"range_hex",render_hex(r.bytes)},{"range_sha256",sha256(r.bytes)},
            {"directory_sha256",r.directory_sha256},{"header_and_chunk_directory_bytes_read",r.directory_bytes_read},
            {"object_directory_bytes_skipped",r.object_directory_bytes_skipped},{"packed_bytes_read",r.packed_bytes_read},
            {"input_bytes_requested",r.directory_bytes_read+r.packed_bytes_read},{"inflated_bytes",r.inflated_bytes},{"blocks",std::move(blocks)}};
        std::cout<<envelope(command,true,std::move(d)).dump()<<'\n';return std::cout?0:2;
    }catch(const Error& e){std::cout<<envelope(command,false,nullptr,Json::Object{{"code",e.code()},{"message",e.what()},{"context",e.context()}}).dump()<<'\n';return 2;}
    catch(const std::exception& e){
        const std::string_view m=e.what();
        std::cout<<envelope(command,false,nullptr,Json::Object{{"code","io_error"},{"message",is_valid_utf8(m)?m:std::string_view("CSG input or output failed")}}).dump()<<'\n';return 2;
    }
}
