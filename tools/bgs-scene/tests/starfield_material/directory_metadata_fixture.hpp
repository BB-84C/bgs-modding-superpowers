#pragma once
#include "base_map_fixture.hpp"

namespace directory_fixture {
using namespace base_fixture;
inline void replace_word(Bytes& b,size_t at,uint64_t value,size_t width=4) {
    for(size_t i=0;i<width;++i)b.at(at+i)=uint8_t(value>>(i*8));
}
struct DirectoryFixture {
    Tiny t;
    uint32_t directory{},component{};
    Bytes user,map;
    std::string root_tag="OBJT",user_tag="USER",map_tag="MAPC";
    bool extra_aux=false,missing_aux=false;
    uint32_t target_type{};
    explicit DirectoryFixture(bool two_layers=false,bool inherited_root=false,bool inherited_blender=false,size_t padding=0)
        :t(two_layers,inherited_root,false,inherited_blender) {
        // Class refs are STRT byte offsets, never pinned fixture/CDB IDs.
        if(padding)t.f.str(std::string(padding,'p'));
        directory=t.f.cls("BSBind::Directory",{{"Name",0xffffff02U},{"Children",0xffffff04U},{"SourceDirectoryHash",0xffffff0fU}},4);
        replace_word(t.f.declarations.back().second,4,0);
        component=t.f.cls("BSBind::DirectoryComponent",{{"upDir",0xffffff05U}});
        replace_word(t.f.declarations.back().second,4,2);
        target_type=directory;
        user=word(directory);put(user,directory);user.resize(23,0x91);
        map=word(0xffffff02U);put(map,0xffffff05U);put(map,1);map.resize(60,0xa7);
    }
    Bytes& schema(uint32_t ref) {
        for(auto& [tag,b]:t.f.declarations)if(tag=="CLAS"&&b.size()>=4) {
            uint32_t n=0;for(size_t i=0;i<4;++i)n|=uint32_t(b[i])<<(i*8);
            if(n==ref)return b;
        }
        throw std::runtime_error("fixture declaration missing");
    }
    void add(uint32_t db=100,uint16_t slot=0) {t.add(db,component,{},slot);}
    FileData build() {
        auto f=t.f;std::vector<std::pair<uint32_t,uint32_t>> rows;
        for(const auto& e:t.entries)rows.emplace_back(e.db,e.key);
        f.components(rows);
        for(const auto& e:t.entries) {
            if(e.ref!=component) {f.event(e.ref,e.bytes,e.diff);continue;}
            Bytes root=word(component);put(root,target_type);append(root,e.bytes);
            f.body.emplace_back(e.diff?"DIFF":root_tag,root);
            f.body.emplace_back(user_tag,user);
            if(!missing_aux)f.body.emplace_back(map_tag,map);
            if(extra_aux)f.body.emplace_back("USRD",word(directory));
        }
        return f.build();
    }
};
inline Replay evaluate(FileData& raw,uint32_t id=100,const PayloadPolicy& policy={}) {
    Database db(raw);std::set<uint32_t> ids;db.add_bases(id,ids);return replay(db,ids,db.events(ids),policy);
}
inline const Component& component_at(const Replay& r,uint32_t db,std::string_view name,uint16_t slot=0) {
    const auto& list=r.states.at(db).components;
    auto it=std::find_if(list.begin(),list.end(),[&](const Component& c){return c.name==name&&c.slot==slot;});
    if(it==list.end())throw std::runtime_error("fixture component missing");return *it;
}
}
