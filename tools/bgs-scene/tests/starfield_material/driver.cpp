#include "bgs_scene/starfield_material.hpp"
#include <iostream>
int wmain(int argc,wchar_t** argv) {
    using namespace bgs::scene;
    try {
        if(argc!=5||std::wstring_view(argv[1])!=L"--cdb"||std::wstring_view(argv[3])!=L"--material") throw Error("invalid_arguments","--cdb FILE --material LOGICAL required");
        auto path=std::filesystem::absolute(argv[2]);FrozenRootProvider provider(path.parent_path());
        auto input=provider.read(path_to_utf8(path.filename()));
        std::cout<<inspect_starfield_material(*input,wide_to_utf8(argv[4])).dump()<<'\n';return 0;
    } catch(const Error& e) {std::cerr<<Json(Json::Object{{"code",e.code()},{"message",e.what()}}).dump()<<'\n';return 1;}
      catch(const std::exception& e) {std::cerr<<e.what()<<'\n';return 2;}
}
