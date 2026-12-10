#include "bgs_scene/fo4_csg.hpp"
#include <zlib.h>
#include <iostream>
#include <sstream>

using namespace bgs::scene;
namespace {
constexpr uint32_t stock_hash=0xddf19a67;
void check(bool yes,const char* why){if(!yes)throw std::runtime_error(why);}
void u32(std::string& s,uint32_t v){for(unsigned i=0;i<4;++i)s.push_back(static_cast<char>(v>>(8*i)));}
std::string packed(const std::string& input){
    uLong n=compressBound(static_cast<uLong>(input.size())); std::string s(n,'\0');
    check(compress2(reinterpret_cast<Bytef*>(s.data()),&n,reinterpret_cast<const Bytef*>(input.data()),static_cast<uLong>(input.size()),6)==Z_OK,"fixture compression");s.resize(n);return s;
}
std::string file(const std::vector<std::string>& blocks){
    std::string s="bcsg";u32(s,1);u32(s,static_cast<uint32_t>(blocks.size()));
    auto off=static_cast<uint32_t>(12+8*blocks.size()+20);
    for(auto& b:blocks){u32(s,static_cast<uint32_t>(b.size()));u32(s,off);off+=static_cast<uint32_t>(b.size());}
    s.append(20,'?');for(auto& b:blocks)s+=b;return s;
}
auto run(const std::string& b,uint64_t at,uint64_t n,uint32_t hash=stock_hash){std::istringstream in(b,std::ios::binary);return read_fo4_csg_range(in,"Fallout4 - Geometry.csg",hash,at,n);}
template<class F>void refuse(std::string_view code,F f){try{f();}catch(const Error& e){if(e.code()==code)return;throw;}throw std::runtime_error("expected refusal");}
void tests(){
    std::string a(65536,'a');a.replace(65532,4,"ABCD");auto x=packed(a), y=packed("EFGHI");auto c=file({x,y});
    const auto r=run(c,65532,9);
    check(std::string(r.bytes.begin(),r.bytes.end())=="ABCDEFGHI","cross block and final byte exact");
    check(r.blocks.size()==2&&r.blocks[0].index==0&&r.blocks[1].index==1&&r.blocks[1].inflated_bytes==5,"block size proof");
    check(r.directory_bytes_read==28&&r.object_directory_bytes_skipped==20&&r.packed_bytes_read==x.size()+y.size()&&r.inflated_bytes==65541,"additive read statistics");
    const auto skip=run(file({"broken unrequested stream",y}),65537,4);
    check(std::string(skip.bytes.begin(),skip.bytes.end())=="FGHI"&&skip.blocks.size()==1&&skip.packed_bytes_read==y.size(),"do not inflate unrequested block");
    refuse("hash_mismatch",[&]{run(c,0,1,0x07f95308);});
    refuse("range_out_of_bounds",[&]{run(c,65540,2);});
    refuse("range_out_of_bounds",[&]{run(c,UINT64_MAX,2);});
    refuse("invalid_arguments",[&]{run(c,0,0);});
    refuse("resource_limit",[&]{run(c,0,fo4_csg_max_range+1ull);});
    refuse("bad_compression",[&]{run(file({x,y+"tail"}),65536,1);});
    refuse("bad_compression",[&]{auto z=y;z.pop_back();run(file({x,z}),65536,1);});
    refuse("bad_compression",[&]{auto z=y;z.back()^=1;run(file({x,z}),65536,1);});
    refuse("bad_compression",[&]{run(file({x,packed(std::string(65537,'z'))}),65536,1);});
    refuse("bad_compression",[&]{run(file({packed("short interior"),y}),0,1);});
    refuse("malformed_input",[&]{auto z=c;z.pop_back();run(z,65536,1);});
    refuse("malformed_input",[&]{auto z=c;z[16]^=1;run(z,0,1);});
    refuse("resource_limit",[&]{auto z=c;z[10]=2;run(z,0,1);});
}
}
int main(){try{tests();std::cout<<"FO4 CSG range and adversarial fixtures passed\n";return 0;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
