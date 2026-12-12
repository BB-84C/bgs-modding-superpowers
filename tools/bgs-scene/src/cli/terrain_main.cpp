#include "bgs_scene/asset.hpp"
#include <fcntl.h>
#include <io.h>
#include <iostream>
#include <map>
#include <charconv>

using namespace bgs::scene;
namespace {
constexpr std::string_view usage="inspect-land --game fallout4|skyrim-se-classic|skyrim-ng --root FROZEN_DATA --input LOGICAL_BTR";
constexpr std::string_view objects_usage="inspect-objects --game fallout4|skyrim-se-classic|skyrim-ng --root FROZEN_DATA --input LOGICAL_BTO";
constexpr std::string_view geometry_usage="inspect-objects-geometry --game skyrim-se-classic --root FROZEN_DATA --input LOGICAL_BTO";
constexpr std::string_view partial_usage="inspect-objects-partial --game fallout4|skyrim-se-classic|skyrim-ng --root FROZEN_DATA --input LOGICAL_BTO";
constexpr std::string_view water_usage="inspect-water --game fallout4|skyrim-se-classic|skyrim-ng --root FROZEN_DATA --input LOGICAL_BTR";
Json envelope(std::string_view command,bool ok,Json data,Json error=nullptr) {
    return Json::Object{{"command",command},{"ok",ok},{"data",std::move(data)},{"error",std::move(error)}};
}
}
int wmain(int argc,wchar_t** argv) {
    _setmode(_fileno(stdout),_O_BINARY);
    const bool partial=argc>1&&std::wstring_view(argv[1])==L"inspect-objects-partial";
    const bool geometry=argc>1&&std::wstring_view(argv[1])==L"inspect-objects-geometry";
    const bool objects=partial||geometry||(argc>1&&std::wstring_view(argv[1])==L"inspect-objects");
    const bool water=argc>1&&std::wstring_view(argv[1])==L"inspect-water";
    const bool model=argc>1&&std::wstring_view(argv[1])==L"inspect-fo4-model-geometry";
    constexpr auto model_usage="inspect-fo4-model-geometry --game fallout4 --root FROZEN_DATA --input LOGICAL_NIF --block INDEX";
    const auto command=model?"inspect-fo4-model-geometry":geometry?"inspect-objects-geometry":partial?"inspect-objects-partial":objects?"inspect-objects":water?"inspect-water":"inspect-land";
    try {
        if(argc==2&&(std::wstring_view(argv[1])==L"help"||std::wstring_view(argv[1])==L"--help")) {
            std::cout<<envelope("help",true,Json::Object{{"usage",usage},{"inspect_objects_usage",objects_usage},{"inspect_objects_geometry_usage",geometry_usage},{"inspect_objects_partial_usage",partial_usage},{"inspect_water_usage",water_usage},{"inspect_fo4_model_geometry_usage",model_usage},{"scope","CPU-only BS100/BS130 terrain data; no textures opened or graphics device created"}}).dump()<<'\n';return 0;
        }
        if(argc!=(model?10:8)||(!model&&!water&&!objects&&std::wstring_view(argv[1])!=L"inspect-land"))throw Error("invalid_arguments",std::string(model?model_usage:geometry?geometry_usage:partial?partial_usage:objects?objects_usage:water?water_usage:usage));
        std::map<std::string,std::string,std::less<>> args;
        for(int i=2;i<argc;i+=2) {
            auto key=wide_to_utf8(argv[i]);auto value=wide_to_utf8(argv[i+1]);
            if((key!="--game"&&key!="--root"&&key!="--input"&&!(model&&key=="--block"))||value.empty()||!args.emplace(key,std::move(value)).second)
                throw Error("invalid_arguments","Expected distinct --game, --root and --input options",Json::Object{{"option",key}});
        }
        auto root=path_from_utf8(args.at("--root"));
        if(!root.is_absolute()||root==root.root_path())throw Error("invalid_arguments","Expected an explicit absolute frozen-data directory, not a drive root");
        FrozenRootProvider provider(root,32ULL*1024*1024);
        const auto& game=args.at("--game");const auto& input=args.at("--input");
        if(model) {
            if(game!="fallout4")throw Error("unsupported_game","Model geometry diagnostic requires fallout4");
            const auto& token=args.at("--block");uint32_t selected{};
            const auto [last,ec]=std::from_chars(token.data(),token.data()+token.size(),selected);
            if(ec!=std::errc{}||last!=token.data()+token.size())throw Error("invalid_arguments","Expected an unsigned decimal --block index");
            std::cout<<envelope(command,true,inspect_fo4_model_geometry(provider,input,selected)).dump()<<'\n';return 0;
        }
        if(geometry&&game!="skyrim-se-classic")
            throw Error("unsupported_game","Geometry diagnostic requires skyrim-se-classic");
        if(objects&&game!="fallout4"&&(game!="skyrim-ng"&&game!="skyrim-se-classic"))
            throw Error("unsupported_game","Object LOD requires fallout4, skyrim-se-classic or skyrim-ng");
        auto data=geometry?inspect_skyrim_classic_object_geometry(provider,input):water?(game=="fallout4"?fo4_terrain_water_to_json(load_fo4_terrain_water(provider,input)):
                       skyrim_terrain_water_to_json(load_skyrim_terrain_water(provider,game,input))):
            partial?(game=="fallout4"?fo4_object_lod_partial_to_json(load_fo4_object_lod_partial(provider,input)):inspect_skyrim_object_lod_partial(provider,game,input)):
            (objects?(game=="fallout4"?fo4_object_lod_to_json(load_fo4_object_lod(provider,input)):inspect_skyrim_object_lod(provider,game,input)):
             (game=="fallout4"?fo4_terrain_land_to_json(load_fo4_terrain_land(provider,input)):
              skyrim_terrain_land_to_json(load_skyrim_terrain_land(provider,game,input))));
        std::cout<<envelope(command,true,std::move(data)).dump()<<'\n';return 0;
    }catch(const Error& e){std::cout<<envelope(command,false,nullptr,Json::Object{{"code",e.code()},{"message",e.what()},{"context",e.context()}}).dump()<<'\n';return 2;}
    catch(const std::exception& e){std::cout<<envelope(command,false,nullptr,Json::Object{{"code","io_error"},{"message",e.what()}}).dump()<<'\n';return 2;}
}
