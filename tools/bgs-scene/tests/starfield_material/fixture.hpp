#pragma once
#include "../../src/starfield_material/internal.hpp"
#include <bit>
#include <functional>

namespace fixture {
using namespace bgs::scene;
using namespace bgs::scene::sfmat;
using Bytes=std::vector<uint8_t>;
inline void put(Bytes& b,uint64_t v,size_t n=4) {for(size_t i=0;i<n;++i)b.push_back(uint8_t(v>>(8*i)));}
inline void append(Bytes& b,const Bytes& more) {b.insert(b.end(),more.begin(),more.end());}
inline Bytes word(uint64_t v,size_t n=4) {Bytes b;put(b,v,n);return b;}
struct Fixture {
    Bytes strings; std::map<std::string,uint32_t> refs;std::vector<std::pair<std::string,Bytes>> declarations,body;
    uint32_t str(std::string name) {if(refs.contains(name))return refs.at(name);auto r=uint32_t(strings.size());refs[name]=r;strings.insert(strings.end(),name.begin(),name.end());strings.push_back(0);return r;}
    uint32_t cls(std::string name,std::vector<std::pair<std::string,uint32_t>> fields,uint16_t flags=0) {
        auto r=str(name);Bytes b;put(b,r);put(b,1);put(b,flags,2);put(b,fields.size(),2);
        for(auto& [field,type]:fields){put(b,str(field));put(b,type);put(b,777,2);put(b,999,2);}declarations.emplace_back("CLAS",b);return r;
    }
    void indices(bool wide=false) {
        cls(std::string(object_info),std::vector<std::pair<std::string,uint32_t>>(wide?5:4,{"f",0xffffff0d}));
        cls(std::string(component_info),{{"f",0xffffff0d},{"g",0xffffff0d}});
        cls(std::string(edge_info),{{"f",0xffffff0d},{"g",0xffffff0d},{"h",0xffffff0b},{"i",0xffffff0b}});
    }
    static Bytes object(Identity pid,uint32_t id,uint32_t base=0,bool wide=false,Identity parent={}) {
        Bytes b;for(auto x:pid)put(b,x);put(b,id);put(b,base);if(wide)for(auto x:parent)put(b,x);put(b,1,1);return b;
    }
    void list(std::string_view name,const std::vector<Bytes>& rows) {Bytes b;put(b,str(std::string(name)));put(b,rows.size());for(auto& row:rows)append(b,row);body.emplace_back("LIST",b);}
    void components(const std::vector<std::pair<uint32_t,uint32_t>>& rows) {std::vector<Bytes>b;for(auto [id,key]:rows){auto r=word(id);put(r,key);b.push_back(r);}list(component_info,b);}
    void event(uint32_t ref,Bytes value,bool diff=false) {Bytes b=word(ref);append(b,value);body.emplace_back(diff?"DIFF":"OBJT",b);}
    FileData build() const {
        FileData out; auto chunk=[&](std::string_view tag,const Bytes& b){out.bytes.insert(out.bytes.end(),tag.begin(),tag.end());put(out.bytes,b.size());append(out.bytes,b);};
        Bytes beth=word(4);put(beth,3+declarations.size()+body.size());chunk("BETH",beth);chunk("STRT",strings);chunk("TYPE",word(declarations.size()));
        for(const auto& [tag,b]:declarations)chunk(tag,b);for(const auto& [tag,b]:body)chunk(tag,b);
        // In-memory fixture metadata only. No consumer writes this path.
        out.source={"memory.cdb",{},out.bytes.size(),sha256(out.bytes)};return out;
    }
};
inline constexpr std::string_view query="materials/tests/native.mat";
inline Identity terminal(uint32_t type=0x7ea3660c) {return {type,0x0074616d,0x1d95562f};}
inline FileData minimal() {
    Fixture f;f.indices();auto cls=f.cls("BSComponentDB::CTName",{{"Name",0xffffff02}});
    f.list(object_info,{Fixture::object(terminal(),1),Fixture::object(resource_id(query),2,1)});f.components({{2,0}});
    Bytes s;put(s,4,2);s.insert(s.end(),{'t','e','s','t'});f.event(cls,s);return f.build();
}
}
