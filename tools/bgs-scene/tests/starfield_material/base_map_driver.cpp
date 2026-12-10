#include "bgs_scene/starfield_material.hpp"
#include <iostream>
int wmain(int argc,wchar_t** argv) {
    using namespace bgs::scene;
    try {
        if(argc!=7||std::wstring_view(argv[1])!=L"--cdb"||std::wstring_view(argv[3])!=L"--material"||std::wstring_view(argv[5])!=L"--static-uv1-vertices")throw Error("invalid_arguments","--cdb FILE --material LOGICAL --static-uv1-vertices COUNT required; explicit test context, not NIF evidence");
        auto path=std::filesystem::absolute(argv[2]);FrozenRootProvider provider(path.parent_path());auto input=provider.read(path_to_utf8(path.filename()));
        std::wstring count_text(argv[6]);size_t used=0;
        if(count_text.empty()||count_text.find_first_not_of(L"0123456789")!=std::wstring::npos)throw Error("invalid_arguments","decimal vertex count required");
        auto count=std::stoul(count_text,&used);if(used!=count_text.size()||!count||count>0xffffffffULL)throw Error("invalid_arguments","vertex count range");
        auto output=project_starfield_base_map(*input,wide_to_utf8(argv[4]),{uint32_t(count),uint32_t(count),0,0,true});
        const auto& m=output.material;
        std::cout<<Json(Json::Object{{"material",Json::Object{{"source_sha256",m.source.sha256},{"source_path",path_to_utf8(m.source.physical_path)},{"diffuse_logical",m.diffuse_logical},{"uv_scale",Json::Array{m.uv_scale.x,m.uv_scale.y}},{"uv_offset",Json::Array{m.uv_offset.x,m.uv_offset.y}},{"wrap_u",m.wrap_u},{"wrap_v",m.wrap_v},{"alpha",m.alpha},{"alpha_blend",m.alpha_blend},{"alpha_test",m.alpha_test},{"two_sided",m.two_sided},{"z_write",m.z_write},{"z_test",m.z_test}}},{"projection",output.evidence},{"context_authority","explicit synthetic static UV1-only context supplied by test driver; assembler must prove NIF/mesh facts"}}).dump()<<'\n';return 0;
    }catch(const Error& e){std::cerr<<Json(Json::Object{{"code",e.code()},{"message",e.what()},{"context",e.context()}}).dump()<<'\n';return 1;}
    catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 2;}
}
