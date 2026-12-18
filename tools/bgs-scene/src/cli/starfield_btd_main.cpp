#include "bgs_scene/starfield_btd.hpp"
#include <charconv>
#include <fcntl.h>
#include <io.h>
#include <iostream>
#include <map>

using namespace bgs::scene;
namespace {
constexpr std::string_view height_command="inspect-btd-cell", surface_command="inspect-btd-surface-cell";
constexpr std::string_view usage="inspect-btd-cell --root ABSOLUTE_FROZEN_DATA --input terrain/FILE.btd --x CELL_X --y CELL_Y";
constexpr std::string_view surface_usage="inspect-btd-surface-cell --root ABSOLUTE_FROZEN_DATA --input terrain/FILE.btd --x CELL_X --y CELL_Y";
Json envelope(std::string_view op,bool ok,Json data,Json error=nullptr) {
    return Json::Object{{"command",op},{"ok",ok},{"data",std::move(data)},{"error",std::move(error)}};
}
int32_t coord(std::string_view s,std::string_view field) {
    int32_t n{};const auto [p,e]=std::from_chars(s.data(),s.data()+s.size(),n);
    if(e!=std::errc{}||p!=s.data()+s.size())throw Error("invalid_arguments","Expected signed decimal cell coordinate",Json::Object{{"field",field}});
    return n;
}
}
int wmain(int argc,wchar_t** argv) {
    _setmode(_fileno(stdout),_O_BINARY);
    const bool surface=argc>1&&std::wstring_view(argv[1])==L"inspect-btd-surface-cell";
    const bool layout=argc>1&&std::wstring_view(argv[1])==L"inspect-btd-layout";
    const auto command=layout?"inspect-btd-layout":surface?surface_command:height_command;
    try {
        if(argc==2&&std::wstring_view(argv[1])==L"--help") {
            std::cout<<envelope("help",true,Json::Object{{"usage",usage},{"height_lod","--lod 0..3 selects the tile containing CELL_X, CELL_Y"},{"scope","Starfield fixed-world BTDB v6 and inspect-btd-layout; CPU only"}}).dump()<<'\n';return 0;
        }
        const bool with_lod=!surface&&!layout&&argc==12;
        if(argc!=(layout?6:with_lod?12:10)||wide_to_utf8(argv[1])!=command)throw Error("invalid_arguments",std::string(surface?surface_usage:usage));
        std::map<std::string,std::string,std::less<>> args;
        for(int i=2;i<argc;i+=2){
            const auto k=wide_to_utf8(argv[i]),v=wide_to_utf8(argv[i+1]);
            if(v.empty()||(k!="--root"&&k!="--input"&&(layout||(k!="--x"&&k!="--y"&&!(with_lod&&k=="--lod"))))||!args.emplace(k,v).second)
                throw Error("invalid_arguments","Expected four distinct BTDB arguments");
        }
        const auto root=path_from_utf8(args.at("--root"));
        if(!root.is_absolute()||root==root.root_path())throw Error("invalid_arguments","Expected an absolute frozen-data directory, not a drive root");
        const auto x=layout?0:coord(args.at("--x"),"--x"),y=layout?0:coord(args.at("--y"),"--y");
        FrozenRootProvider provider(root,starfield_btd_max_file_extent);
        const auto payload=envelope(command,true,layout?inspect_starfield_btd_layout(provider,args.at("--input")):
            surface?inspect_starfield_btd_surface_cell(provider,args.at("--input"),x,y):
            inspect_starfield_btd_height_lod(provider,args.at("--input"),x,y,with_lod?coord(args.at("--lod"),"--lod"):0)).dump();
        if(payload.size()>256*1024)throw Error("resource_limit","BTDB JSON exceeds 256 KiB");
        std::cout<<payload<<'\n';return std::cout?0:2;
    }catch(const Error& e){std::cout<<envelope(command,false,nullptr,Json::Object{{"code",e.code()},{"message",e.what()},{"context",e.context()}}).dump()<<'\n';}
    catch(const std::exception& e){const std::string_view m=e.what();std::cout<<envelope(command,false,nullptr,Json::Object{{"code","io_error"},{"message",is_valid_utf8(m)?m:std::string_view("BTDB input or output failed")}}).dump()<<'\n';}
    return 2;
}
