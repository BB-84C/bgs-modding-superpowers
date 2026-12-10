#include "base_map_fixture.hpp"
#include <iostream>
int main() {
    try {base_fixture::Tiny t(true);t.shader_value();t.bool_value(105,false);auto file=t.build();auto out=bgs::scene::project_starfield_base_map(file,fixture::query,base_fixture::context());
        if(out.material.diffuse_logical!="textures/tests/diffuse.dds"||out.material.two_sided||out.material.source.sha256!=file.source.sha256)throw std::runtime_error("wrong checked projection");
        std::cout<<"PASS raw typed CDB -> checked reference baseMap, inactive RGB layer retained\n";return 0;
    }catch(const std::exception& e){std::cerr<<"checked baseMap missing/broken: "<<e.what()<<'\n';return 1;}
}
