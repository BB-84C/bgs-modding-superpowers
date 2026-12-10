#include "fixture.hpp"
#include <iostream>
int main() {
    try {
        auto input=fixture::minimal();auto actual=bgs::scene::inspect_starfield_material(input,fixture::query).dump();
        if(actual.find("\"target_db_id\":2")==std::string::npos||actual.find("\"value\":\"test\"")==std::string::npos||actual.find(input.source.sha256)==std::string::npos) return 2;
        std::cout<<"public raw CDB query -> typed test String and caller SHA: PASS\n";return 0;
    } catch(const std::exception& e) {std::cerr<<"missing raw CDB inspection: "<<e.what()<<'\n';return 1;}
}
