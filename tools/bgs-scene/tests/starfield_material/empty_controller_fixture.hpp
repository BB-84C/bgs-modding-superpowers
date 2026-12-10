#pragma once
#include "fixture.hpp"
#include <algorithm>

namespace empty_controller_fixture {
using namespace fixture;
inline void replace_word(Bytes& b,size_t at,uint64_t value,size_t width=4) {
    for(size_t i=0;i<width;++i)b.at(at+i)=uint8_t(value>>(8*i));
}
struct ControllerFixture {
    Fixture f;
    uint32_t component{},controllers{},param{};
    struct Entry {
        uint32_t db{},key{},ref{};
        Bytes payload;
        std::vector<std::pair<std::string,Bytes>> aux;
        std::string tag="OBJT";
    };
    std::vector<Entry> entries;
    explicit ControllerFixture(size_t padding=0) {
        f.indices();if(padding)f.str(std::string(padding,'p'));
        controllers=f.cls("BSBind::Controllers",{{"MappingsA",0xffffff03U},{"UseRandomOffset",0xffffff10U}});
        auto& target=f.declarations.back().second;
        replace_word(target,4,0);replace_word(target,20,0,2);replace_word(target,22,24,2);
        replace_word(target,32,24,2);replace_word(target,34,1,2);
        component=f.cls("BSBind::ControllerComponent",{{"upControllers",0xffffff05U}});
        auto& root=f.declarations.back().second;
        replace_word(root,4,0);replace_word(root,20,0,2);replace_word(root,22,8,2);
        param=f.cls("BSMaterial::ParamBool",{{"Value",0xffffff10U}});
        f.list(object_info,{Fixture::object(terminal(),1),Fixture::object({10,8,9},10,1),
            Fixture::object({20,8,9},20,10),Fixture::object({30,8,9},30,20),Fixture::object({40,8,9},40,10)});
    }
    Bytes& schema(uint32_t ref) {
        for(auto& [tag,b]:f.declarations)if(tag=="CLAS"&&b.size()>=4) {
            uint32_t n=0;for(size_t i=0;i<4;++i)n|=uint32_t(b[i])<<(8*i);
            if(n==ref)return b;
        }
        throw std::runtime_error("fixture schema missing");
    }
    Entry& controller(uint32_t db=10,uint32_t key=0) {
        Bytes payload=word(controllers);put(payload,0,1);
        Bytes list=word(0xffffff01U);put(list,0);
        entries.push_back({db,key,component,std::move(payload),{{"LIST",std::move(list)}},"OBJT"});
        return entries.back();
    }
    Entry& empty_diff(uint32_t db=10,uint32_t key=0,uint16_t marker=0xffff) {
        entries.push_back({db,key,component,word(marker,2),{},"DIFF"});
        return entries.back();
    }
    void boolean(uint32_t db,bool value,uint16_t slot=0) {entries.push_back({db,slot,param,word(value,1),{},"OBJT"});}
    FileData build() const {
        auto out=f;std::vector<std::pair<uint32_t,uint32_t>> rows;
        for(const auto& e:entries)rows.emplace_back(e.db,e.key);
        out.components(rows);
        for(const auto& e:entries) {
            auto root=word(e.ref);append(root,e.payload);out.body.emplace_back(e.tag,root);
            for(const auto& aux:e.aux)out.body.push_back(aux);
        }
        return out.build();
    }
};
inline std::set<uint32_t> selection(const Database& db,uint32_t target=30) {
    std::set<uint32_t> ids;db.add_bases(target,ids);return ids;
}
inline Replay evaluate(FileData& raw,uint32_t target=30,const PayloadPolicy& policy={},
    ReplayProfile profile=ReplayProfile::empty_controller_static_v1) {
    Database db(raw);auto ids=selection(db,target);return replay(db,ids,db.events(ids),policy,profile);
}
inline const Component& component_at(const Replay& r,uint32_t db,std::string_view name,uint16_t slot=0) {
    const auto& list=r.states.at(db).components;
    auto it=std::find_if(list.begin(),list.end(),[&](const Component& c){return c.name==name&&c.slot==slot;});
    if(it==list.end())throw std::runtime_error("fixture component missing");return *it;
}
inline Event controller_event(const Database&,const std::vector<Event>& events) {
    auto it=std::find_if(events.begin(),events.end(),[](const Event& e){return e.name=="BSBind::ControllerComponent";});
    if(it==events.end())throw std::runtime_error("fixture event missing");return *it;
}
}
