#include "empty_controller_fixture.hpp"
#include <iostream>
#include <tuple>

using namespace empty_controller_fixture;
namespace {
size_t controls=0;
void require(bool ok,const char* why) {++controls;if(!ok)throw std::runtime_error(why);}
template<class F> void rejects(F&& fn,std::string_view code="unsupported_empty_controller") {
    try {fn();}catch(const Error& e) {require(e.code()==code,"unexpected rejection code");return;}
    throw std::runtime_error("unsupported controller/control accepted");
}
void rejected_fixture(ControllerFixture& f) {
    auto raw=f.build();
    rejects([&]{evaluate(raw);});
    rejects([&]{evaluate(raw,30,[](const Event&){return false;});});
}
void finite_codec() {
    for(size_t padding:{size_t(0),size_t(173)}) {
        ControllerFixture f(padding);f.controller(10,0xabcd0000U);f.boolean(10,true);
        auto raw=f.build();Database db(raw);auto ids=selection(db);auto events=db.events(ids);
        auto e=controller_event(db,events);auto d=decode_empty_controller_static(db,e,{});
        require(d.value->kind=="qualified-empty-controller"&&d.value->state=="local_observed","dedicated source kind/state");
        require(d.value->children.empty()&&!d.value->controller_default_reset,"not generic List or reset marker");
        const auto& x=*d.value->empty_controller;
        require(x.target_type_ref==f.controllers&&x.list_element_type_ref==0xffffff01U&&x.mapping_count==0&&x.random_offset==0,"exact observed values, dynamic target type");
        require(d.tokens.size()==5,"five typed tokens");
        require(retained_units(d.value)==3,"source value + observed history + descriptor retention units");
        size_t total=0;
        for(const auto ordinal:{e.ordinal,e.ordinal+1}) {
            const auto& c=db.chunks[ordinal];size_t at=c.payload();
            for(const auto& t:d.tokens)if(t.ordinal==ordinal) {
                require(t.offset==at,"physical chunk token continuity");
                for(size_t i=0;i<t.width;++i)require(raw.bytes.at(t.offset+i)==uint8_t(t.bits>>(8*i)),"independent per-token byte re-encoding");
                at+=t.width;total+=t.width;
            }
            require(at==c.end(),"each physical chunk fully closed");
        }
        require(total==17,"17 source body bytes, not headers");
        require(d.tokens[2].ordinal==e.ordinal&&d.tokens[2].width==1,"bool belongs to root, not LIST");
        auto j=empty_controller_event_json(db,d).dump();
        for(auto text:{"empty-controller-static-v1","MappingsA","UseRandomOffset","upControllers","component_info_index","field_roundtrip","source_enum","raw_hex"})
            require(j.find(text)!=std::string::npos,"event evidence missing schema/source/token fact");
        require(j.find(raw.source.sha256)!=std::string::npos,"CDB identity preserved");
        auto v=value_json(db,d.value).dump();
        require(v.find("\"value_bits\"")==std::string::npos&&v.find("\"value\":0")==std::string::npos&&v.find("\"fields\":[]")==std::string::npos,"specialized value never scalar zero/empty class");
        require(retained_units(d.value)>retained_units(std::make_shared<Value>()),"descriptor and observed history charged");
        auto r=replay(db,ids,events,[](const Event&){return false;},ReplayProfile::empty_controller_static_v1);
        require(r.events.size()==1&&r.events.front().event.ordinal==e.ordinal&&r.dispositions.at(e.ordinal)==PayloadDisposition::typed,"qualification before relevance");
        require(!component_at(r,10,"BSBind::ControllerComponent").payload_skipped,"qualified event cannot become payload skip");
        rejects([&]{replay(db,ids,events);},"unsupported_selected_type");
        rejects([&]{decode(db,e,{});},"unsupported_selected_type");
        auto ignored=events;for(auto& event:ignored)event.ignored=true;
        auto skipped=replay(db,ids,ignored,{},ReplayProfile::empty_controller_static_v1);
        require(skipped.events.empty()&&skipped.controller_resets.empty()&&skipped.dispositions.at(e.ordinal)==PayloadDisposition::source_ignored,"source-ignored precedence unchanged");
        // Keep the following DIFF a separate generic root, never Controller aux.
        auto diff=f;diff.entries.back().tag="DIFF";diff.entries.back().payload=word(0,2);put(diff.entries.back().payload,0,1);put(diff.entries.back().payload,0xffff,2);
        auto diff_raw=diff.build();require(evaluate(diff_raw).events.size()==2,"subsequent ordinary DIFF remains separate event");
    }
}
void invalid_profiles() {
    for(bool target:{false,true}) {
        for(auto [at,width,value]:std::vector<std::tuple<size_t,size_t,uint32_t>>{{4,4,1},{8,2,1},{8,2,4},{10,2,0},{12,4,0},{16,4,0xffffff0dU},{20,2,1},{22,2,7}}) {
            ControllerFixture f;auto ref=target?f.controllers:f.component;
            auto& b=f.schema(ref);
            // Field-count mutations need a matching CLAS extent to reach codec.
            if(at==10)b.resize(12);
            replace_word(b,at,value,width);f.controller();rejected_fixture(f);
        }
    }
    for(auto [at,width,value]:std::vector<std::tuple<size_t,size_t,uint32_t>>{{24,4,0},{28,4,0xffffff0dU},{32,2,23},{34,2,2}}) {
        ControllerFixture f;replace_word(f.schema(f.controllers),at,value,width);f.controller();rejected_fixture(f);
    }
    for(uint32_t target:{0xffffff01U,0xffffff05U,10U,130U,131U}) {
        ControllerFixture f;auto& e=f.controller();replace_word(e.payload,0,target);rejected_fixture(f);
    }
    {ControllerFixture f;auto& e=f.controller();replace_word(e.payload,0,f.component);rejected_fixture(f);}
    for(uint8_t b:{uint8_t(1),uint8_t(2),uint8_t(255)}) {ControllerFixture f;f.controller().payload.back()=b;rejected_fixture(f);}
    for(uint32_t count:{1U,0xffffffffU}) {ControllerFixture f;replace_word(f.controller().aux[0].second,4,count);rejected_fixture(f);}
    for(uint32_t type:{0xffffff02U,0xffffff05U}) {ControllerFixture f;replace_word(f.controller().aux[0].second,0,type);rejected_fixture(f);}
    for(size_t size:{size_t(4),size_t(6)}) {ControllerFixture f;f.controller().payload.resize(size);rejected_fixture(f);}
    for(size_t size:{size_t(4),size_t(9)}) {ControllerFixture f;f.controller().aux[0].second.resize(size);rejected_fixture(f);}
    {ControllerFixture f;f.controller(10,1);rejected_fixture(f);}
    {ControllerFixture f;f.controller().tag="DIFF";rejected_fixture(f);}
    {ControllerFixture f;f.controller().aux.clear();rejected_fixture(f);}
    for(auto tag:{"USER","USRD","MAPC"}) {ControllerFixture f;f.controller().aux[0].first=tag;rejected_fixture(f);}
    {ControllerFixture f;f.controller().aux.emplace_back("LIST",word(0xffffff01U));rejected_fixture(f);}
    // A later qualified overwrite cannot hide an earlier unsupported source.
    {ControllerFixture f;f.controller().payload.back()=1;f.controller();rejected_fixture(f);}
}
void seam_and_serializer_guards() {
    ControllerFixture f;f.controller();auto raw=f.build();Database db(raw);auto ids=selection(db);auto events=db.events(ids);auto e=controller_event(db,events);
    for(auto name:{"BSBind::ControllerComponent","BSBind::Controllers"}) {
        auto before=db.classes.at(name).offset;db.classes.at(name).offset=db.chunks[e.ordinal].offset;
        rejects([&]{decode_empty_controller_static(db,e,{});});db.classes.at(name).offset=before;
    }
    auto bad=e;bad.auxiliary[0]=db.chunks.size();rejects([&]{decode_empty_controller_static(db,bad,{});});
    bad=e;bad.auxiliary[0]=e.ordinal;rejects([&]{decode_empty_controller_static(db,bad,{});});
    auto chunk=db.chunks[e.ordinal+1];db.chunks[e.ordinal+1].offset++;
    rejects([&]{decode_empty_controller_static(db,e,{});});db.chunks[e.ordinal+1]=chunk;
    chunk=db.chunks[e.ordinal+1];db.chunks[e.ordinal+1].size=raw.bytes.size();
    rejects([&]{decode_empty_controller_static(db,e,{});});db.chunks[e.ordinal+1]=chunk;
    auto d=decode_empty_controller_static(db,e,{});
    auto broken=d;broken.tokens[3].ordinal=e.ordinal;rejects([&]{empty_controller_event_json(db,broken);});
    broken=d;broken.tokens[0].bits^=1;rejects([&]{empty_controller_event_json(db,broken);});
    auto n=clone(d.value);n->empty_controller.reset();rejects([&]{value_json(db,n);});
    n=clone(d.value);n->controller_default_reset=Copy{};rejects([&]{value_json(db,n);});
    n=clone(d.value);n->empty_controller->mapping_count=1;rejects([&]{value_json(db,n);});
    n=clone(d.value);n->kind="scalar";rejects([&]{value_json(db,n);});
    n=clone(d.value);n->origin.reset();rejects([&]{value_json(db,n);});
    // A previous Directory-like USER/MAPC pair is not eligible as this aux.
    bad=e;bad.auxiliary={e.ordinal-1,e.ordinal+1};rejects([&]{decode_empty_controller_static(db,bad,{});});
    // Direct seam with a forged root tag must reject USER/USRD too.
    auto root=db.chunks[e.ordinal];
    for(auto tag:{"USER","USRD"}) {db.chunks[e.ordinal].tag=tag;rejects([&]{decode_empty_controller_static(db,e,{});});}
    db.chunks[e.ordinal]=root;
}
void copy_reset_and_order() {
    ControllerFixture f;f.boolean(10,false);f.controller();f.boolean(20,false,1);
    f.boolean(10,true);f.controller();f.boolean(20,true,2);
    auto raw=f.build();Database db(raw);auto ids=selection(db);auto events=db.events(ids);
    auto r=replay(db,ids,events,{},ReplayProfile::empty_controller_static_v1);
    require(r.controller_resets.size()==2,"first-derived copy and EOF flatten each record reset");
    const auto& first=r.controller_resets[0];const auto& second=r.controller_resets[1];
    require(first.copy.db==20&&first.copy.from==10&&first.copy.ordinal==events[2].ordinal,"copy before first derived event");
    require(second.copy.db==30&&second.copy.from==20&&!second.copy.ordinal,"EOF flatten copy");
    require(first.component_index==1&&first.slot==0&&first.class_name=="BSBind::ControllerComponent","component identity/order preserved");
    require(first.source_value->kind=="qualified-empty-controller"&&second.source_value==first.default_value,"multilevel copy uses prior marker as source");
    require(first.default_value!=first.source_value&&second.default_value!=first.default_value,"fresh allocation on every copy, not clone/shared default");
    for(const auto& reset:r.controller_resets) {
        const auto& n=reset.default_value;
        require(n->kind=="reference-unapplied-controller-default"&&n->controller_default_reset&&!n->empty_controller,"dedicated reset marker");
        require(!n->origin&&n->history.empty()&&n->inheritance.empty()&&n->children.empty(),"default has no wire origin/history/fields");
        auto j=controller_reset_json(db,reset).dump();
        require(j.find("allocator_zeroing_unknown")!=std::string::npos&&j.find("declared_field_count")!=std::string::npos,"honest default evidence");
        auto value=value_json(db,n).dump();
        require(value.find("mapping_count")==std::string::npos&&value.find("random_offset")==std::string::npos&&value.find("value_bits")==std::string::npos,"no invented constructor field values");
    }
    require(!std::get<bool>(component_at(r,20,"BSMaterial::ParamBool").value->children[0]->scalar),"ordinary base snapshot precedes late true");
    require(std::get<bool>(component_at(r,10,"BSMaterial::ParamBool").value->children[0]->scalar),"late base true applied only to base");
    require(component_at(r,20,"BSMaterial::ParamBool").value!=component_at(r,10,"BSMaterial::ParamBool").value,"ordinary copy still clones");
    require(component_at(r,30,"BSMaterial::ParamBool").value->inheritance.size()==2,"ordinary multilevel inheritance retained");
    require(component_at(r,20,"BSBind::ControllerComponent").value==first.default_value,"late base Controller update does not overwrite derived marker");
    require(first.source_value!=component_at(r,10,"BSBind::ControllerComponent").value,"source reset snapshot not mutated by later same-slot source update");
    size_t sources=0,tokens=0;for(const auto& d:r.events)if(d.value->empty_controller){++sources;tokens+=d.tokens.size();}
    require(sources==2&&tokens==10,"reset never pads observed source events/tokens");
    auto broken=first;broken.default_value=first.source_value;rejects([&]{controller_reset_json(db,broken);});
    broken=first;broken.copy.from=40;rejects([&]{controller_reset_json(db,broken);});
    auto bad_marker=clone(first.default_value);bad_marker->controller_default_reset->new_base=40;
    rejects([&]{value_json(db,bad_marker);});
    bad_marker=clone(first.default_value);bad_marker->origin=first.source_value->origin;
    rejects([&]{value_json(db,bad_marker);});
    bad_marker=clone(first.default_value);bad_marker->controller_default_reset.reset();
    rejects([&]{value_json(db,bad_marker);});
    // Counterfactual delayed copy: ignore the actual first derived trigger.
    auto mutant=events;mutant[2].ignored=true;
    auto wrong=replay(db,ids,mutant,{},ReplayProfile::empty_controller_static_v1);
    require(std::get<bool>(component_at(wrong,20,"BSMaterial::ParamBool").value->children[0]->scalar),"test distinguishes wrong late base-copy timing");
    require(wrong.controller_resets.front().source_value->origin->ordinal!=first.source_value->origin->ordinal,"late-copy mutant snapshots different Controller source");
    // Later full OBJT replaces a marker; earlier source/reset evidence survives.
    ControllerFixture overwrite;overwrite.controller();overwrite.boolean(20,false);overwrite.controller(20);
    overwrite.controller(20,0x12340000U);auto overwritten=overwrite.build();auto updates=evaluate(overwritten);
    const auto& value=component_at(updates,20,"BSBind::ControllerComponent");
    require(value.value->empty_controller&&!value.value->controller_default_reset&&value.ordinals.size()==3,"same name+slot full updates replace marker, raw key high bits do not split identity");
    require(value.value->history.size()==2&&!value.value->history.front().prior_inheritance.empty(),"observed overwrite records prior reset copy without false wire origin");
    require(updates.controller_resets.size()==2&&updates.events.size()==4,"overwrites preserve original events and resets");
    // With no event on the intermediate base, first-derived copy recursively
    // flattens it at the descendant's ordinal, not at EOF or a later base update.
    ControllerFixture recursive;recursive.boolean(10,false);recursive.controller();recursive.boolean(30,true,1);recursive.boolean(10,true);
    auto recursive_raw=recursive.build();Database recursive_db(recursive_raw);auto ri=selection(recursive_db);auto re=recursive_db.events(ri);
    auto rr=replay(recursive_db,ri,re,{},ReplayProfile::empty_controller_static_v1);
    require(rr.controller_resets.size()==2&&rr.controller_resets[0].copy.db==20&&rr.controller_resets[1].copy.db==30&&
        rr.controller_resets[0].copy.ordinal==re[2].ordinal&&rr.controller_resets[1].copy.ordinal==re[2].ordinal,"recursive flatten preserves one triggering source ordinal");
    require(!std::get<bool>(component_at(rr,30,"BSMaterial::ParamBool").value->children[0]->scalar),"recursive ordinary snapshot not recomputed from late base");
    for(const auto& reset:rr.controller_resets)require(!controller_reset_json(recursive_db,reset).dump().empty(),"recursive reset records serialize with descendant trigger");
    // EOF sibling derives independently; no shared marker allocation.
    ControllerFixture siblings;siblings.controller();auto sibling_raw=siblings.build();Database sibling_db(sibling_raw);auto all=selection(sibling_db);sibling_db.add_bases(40,all);
    auto sr=replay(sibling_db,all,sibling_db.events(all),{},ReplayProfile::empty_controller_static_v1);
    require(component_at(sr,20,"BSBind::ControllerComponent").value!=component_at(sr,40,"BSBind::ControllerComponent").value,"sibling copies allocate fresh markers");
}
void old_strict_and_generic_guards() {
    auto plain=minimal();Database db(plain);auto ids=selection(db,2);auto events=db.events(ids);
    auto strict=replay(db,ids,events);auto qualified=replay(db,ids,events,{},ReplayProfile::empty_controller_static_v1);
    require(strict.controller_resets.empty()&&qualified.controller_resets.empty(),"controller-free replay adds no reset entries");
    require(value_json(db,strict.events.front().value)==value_json(db,qualified.events.front().value),"controller-free serialized values unchanged");
    for(uint32_t type:{0xffffff01U,0xffffff03U}) {
        ControllerFixture f;auto other=f.f.cls("BSMaterial::EmittanceSettings",{{"Value",type}});
        f.entries.push_back({10,0,other,word(0),{},"OBJT"});auto raw=f.build();rejects([&]{evaluate(raw);},"unsupported_selected_type");
    }
    {ControllerFixture f;auto user=f.f.cls("BSMaterial::EmittanceSettings",{},4);f.entries.push_back({10,0,user,{}, {},"OBJT"});auto raw=f.build();rejects([&]{evaluate(raw);},"unsupported_selected_type");}
}
constexpr auto v2=ReplayProfile::empty_controller_static_v2;
void diff_v2_codec() {
    for(size_t padding:{size_t(0),size_t(173)}) {
        ControllerFixture f(padding);f.controller();f.empty_diff(10,0xabcd0000U);f.empty_diff();
        auto raw=f.build();Database db(raw);auto ids=selection(db,10);auto events=db.events(ids);
        auto initial=decode_empty_controller_static(db,events[0],{});auto basis=initial.value;
        const auto before=value_json(db,basis);const auto units=retained_units(basis);
        auto d=decode_empty_controller_diff_static_v2(db,events[1],basis);
        require(d.value==basis&&value_json(db,basis)==before&&retained_units(basis)==units,"empty DIFF preserves effective Node, origin/history and retention shape");
        require(d.tokens.size()==2&&d.tokens[0].width==4&&d.tokens[1].width==2&&d.tokens[1].bits==0xffff,"DIFF6 has only type and exact signed -1 marker");
        size_t at=db.chunks[events[1].ordinal].payload();
        for(const auto& t:d.tokens) {
            require(t.ordinal==events[1].ordinal&&t.offset==at,"DIFF token source ordinal/continuity");
            for(size_t i=0;i<t.width;++i)require(raw.bytes.at(at+i)==uint8_t(t.bits>>(8*i)),"independent DIFF6 re-encoding");
            at+=t.width;
        }
        require(at==db.chunks[events[1].ordinal].end(),"DIFF6 closes actual chunk body");
        const auto j=empty_controller_diff_event_json_v2(db,d).dump();
        for(auto term:{"empty-diff-no-field-writes","field_write_count","effective_basis","typed_consumed_body_bytes","empty-controller-static-v2"})
            require(j.find(term)!=std::string::npos,"DIFF event audit missing distinct operation/basis/source fields");
        require(j.find("\"value\":")==std::string::npos,"DIFF does not serialize a field-write payload");
        auto repeated=decode_empty_controller_diff_static_v2(db,events[2],d.value);
        require(repeated.value==basis&&value_json(db,repeated.value)==before,"repeated DIFF never manufactures a new observed origin/history");
        auto r=replay(db,ids,events,[](const Event&){return false;},v2);
        require(r.events.size()==3&&r.events[1].value==r.events[0].value&&r.events[2].value==r.events[0].value,"DIFF before consumer policy, same immutable basis");
        require(r.dispositions.at(events[1].ordinal)==PayloadDisposition::typed&&component_at(r,10,"BSBind::ControllerComponent").ordinals.size()==3,"DIFF events have own typed disposition/component ordinal");
        size_t bytes=0,tokens=0;for(const auto& decoded:r.events)for(const auto& t:decoded.tokens){bytes+=t.width;++tokens;}
        require(bytes==29&&tokens==9,"mixed OBJT17 and two DIFF6 source accounting");
        rejects([&]{decode_empty_controller_static(db,events[1],basis);});
        rejects([&]{replay(db,ids,events,{},ReplayProfile::empty_controller_static_v1);});
        rejects([&]{decode(db,events[1],basis);},"unsupported_selected_type");
        auto broken=d;broken.tokens[1].bits=0x8000;
        rejects([&]{empty_controller_diff_event_json_v2(db,broken);},"unsupported_empty_controller_diff");
        broken=d;broken.tokens[1].ordinal=events[0].ordinal;
        rejects([&]{empty_controller_diff_event_json_v2(db,broken);},"unsupported_empty_controller_diff");
        broken=d;broken.tokens.pop_back();
        rejects([&]{empty_controller_diff_event_json_v2(db,broken);},"unsupported_empty_controller_diff");
        broken=d;broken.tokens[0].offset++;
        rejects([&]{empty_controller_diff_event_json_v2(db,broken);},"unsupported_empty_controller_diff");
        broken=d;broken.tokens[1].width=1;
        rejects([&]{empty_controller_diff_event_json_v2(db,broken);},"unsupported_empty_controller_diff");
        broken=d;broken.tokens[1].encoding="float_bits";
        rejects([&]{empty_controller_diff_event_json_v2(db,broken);},"unsupported_empty_controller_diff");
        broken=d;broken.value.reset();
        rejects([&]{empty_controller_diff_event_json_v2(db,broken);},"unsupported_empty_controller_diff");
    }
}
void diff_v2_negative() {
    auto reject=[&](ControllerFixture& f) {
        auto raw=f.build();rejects([&]{evaluate(raw,20,{},v2);},"unsupported_empty_controller_diff");
        rejects([&]{evaluate(raw,20,[](const Event&){return false;},v2);},"unsupported_empty_controller_diff");
    };
    for(uint16_t marker:{uint16_t(0),uint16_t(1),uint16_t(0x8000),uint16_t(0x8001),uint16_t(0xfffe),uint16_t(0x7fff)}) {
        ControllerFixture f;f.controller();f.empty_diff(20,0,marker);reject(f);
    }
    for(size_t size:{size_t(0),size_t(1),size_t(3),size_t(4)}) {
        ControllerFixture f;f.controller();f.empty_diff(20).payload.resize(size);reject(f);
    }
    {ControllerFixture f;f.controller();f.empty_diff(20,1);reject(f);}
    {ControllerFixture f;f.empty_diff(20);reject(f);}
    for(auto tag:{"LIST","USER","USRD","MAPC"}) {
        ControllerFixture f;f.controller();f.empty_diff(20).aux.emplace_back(tag,word(0xffffff01U));reject(f);
    }
    ControllerFixture f;f.controller();f.empty_diff();auto raw=f.build();Database db(raw);auto ids=selection(db,10);auto events=db.events(ids);
    auto basis=decode_empty_controller_static(db,events[0],{}).value;const auto e=events[1];
    for(auto [at,width,value]:std::vector<std::tuple<size_t,size_t,uint32_t>>{{4,4,1},{8,2,4},{10,2,0},{12,4,0},{16,4,0xffffff0dU},{20,2,1},{22,2,7}}) {
        auto saved=db.classes.at("BSBind::ControllerComponent");auto& c=db.classes.at("BSBind::ControllerComponent");
        if(at==4)c.version=value;else if(at==8)c.flags=uint16_t(value);else if(at==10)c.fields.clear();
        else if(at==12)c.fields[0].name="wrong";else if(at==16)c.fields[0].type_ref=value;
        else if(at==20)c.fields[0].native_offset=uint16_t(value);else c.fields[0].native_size=uint16_t(value);
        (void)width;
        rejects([&]{decode_empty_controller_diff_static_v2(db,e,basis);},"unsupported_empty_controller_diff");db.classes.at(c.name)=saved;
    }
    auto saved=db.classes.at("BSBind::ControllerComponent").offset;
    db.classes.at("BSBind::ControllerComponent").offset=db.chunks[e.ordinal].offset;
    rejects([&]{decode_empty_controller_diff_static_v2(db,e,basis);},"unsupported_empty_controller_diff");
    db.classes.at("BSBind::ControllerComponent").offset=saved;
    auto bad=e;bad.ref=f.controllers;rejects([&]{decode_empty_controller_diff_static_v2(db,bad,basis);},"unsupported_empty_controller_diff");
    bad=e;bad.ignored=true;rejects([&]{decode_empty_controller_diff_static_v2(db,bad,basis);},"unsupported_empty_controller_diff");
    auto n=clone(basis);n->empty_controller.reset();rejects([&]{decode_empty_controller_diff_static_v2(db,e,n);},"unsupported_empty_controller_diff");
    n=clone(basis);n->state="consumer_skipped";rejects([&]{decode_empty_controller_diff_static_v2(db,e,n);},"unsupported_empty_controller_diff");
    n=clone(basis);n->origin->ordinal=e.ordinal;rejects([&]{decode_empty_controller_diff_static_v2(db,e,n);},"unsupported_empty_controller_diff");
    n=clone(basis);n->origin->db=20;rejects([&]{decode_empty_controller_diff_static_v2(db,e,n);},"unsupported_empty_controller_diff");
    n=clone(basis);n->kind="class";rejects([&]{decode_empty_controller_diff_static_v2(db,e,n);},"unsupported_empty_controller_diff");
    n=clone(basis);n->empty_controller->mapping_count=1;rejects([&]{decode_empty_controller_diff_static_v2(db,e,n);},"unsupported_empty_controller_diff");
    // A truncated Event auxiliary list must not hide a real physical USER.
    ControllerFixture hidden;hidden.controller();hidden.empty_diff().aux.emplace_back("USER",word(0));
    auto hraw=hidden.build();Database hdb(hraw);auto hi=selection(hdb,10);auto he=hdb.events(hi);auto hb=decode_empty_controller_static(hdb,he[0],{}).value;
    he[1].auxiliary.clear();rejects([&]{decode_empty_controller_diff_static_v2(hdb,he[1],hb);},"unsupported_empty_controller_diff");
    auto ignored=events;ignored[0].ignored=true;
    rejects([&]{replay(db,ids,ignored,{},v2);},"unsupported_empty_controller_diff");
    ControllerFixture boundary;boundary.controller();boundary.empty_diff();boundary.boolean(10,false);
    auto braw=boundary.build();Database bdb(braw);auto bi=selection(bdb,10);auto be=bdb.events(bi);auto bb=decode_empty_controller_static(bdb,be[0],{}).value;
    auto chunk=bdb.chunks[be[1].ordinal+1];bdb.chunks[be[1].ordinal+1].offset++;
    rejects([&]{decode_empty_controller_diff_static_v2(bdb,be[1],bb);},"unsupported_empty_controller_diff");bdb.chunks[be[1].ordinal+1]=chunk;
    bdb.chunks[be[1].ordinal+1].size=braw.bytes.size();
    rejects([&]{decode_empty_controller_diff_static_v2(bdb,be[1],bb);},"unsupported_empty_controller_diff");
}
void diff_v2_chronology() {
    ControllerFixture f;f.controller();f.boolean(20,false,7);f.empty_diff(20);f.empty_diff(20);
    f.controller(20);f.controller(10);f.empty_diff(30);
    auto raw=f.build();Database db(raw);auto ids=selection(db);auto events=db.events(ids);auto r=replay(db,ids,events,{},v2);
    require(r.controller_resets.size()==2,"DIFF stream retains each fresh-copy reset");
    const auto& marker=r.controller_resets[0].default_value;
    require(r.controller_resets[0].copy.ordinal==events[1].ordinal&&r.events[2].value==marker&&r.events[3].value==marker,"copy before ordinary trigger, repeated zero-write DIFF retains marker");
    require(marker->history.empty()&&!marker->origin&&!marker->empty_controller,"DIFF does not turn unknown default into observed fields");
    require(r.events[4].value!=marker&&r.events[4].value->origin->ordinal==events[4].ordinal,"full OBJT after DIFF allocates a new effective source");
    require(r.controller_resets[1].source_value==r.events[4].value&&r.events[6].value==r.controller_resets[1].default_value,"grandderived DIFF gets fresh copy of current basis, not earlier wire payload");
    require(r.events[0].value!=r.events[5].value&&r.events[0].value->origin->ordinal==events[0].ordinal,"late base OBJT cannot mutate early event basis");
    for(const auto& d:r.events)if(db.chunks[d.event.ordinal].tag=="DIFF") {
        const auto j=empty_controller_diff_event_json_v2(db,d).dump();
        require(j.find("\"field_write_count\":0")!=std::string::npos,"each DIFF independently serializes zero writes");
    }
    ControllerFixture first;first.controller();first.empty_diff(20);auto first_raw=first.build();auto one=evaluate(first_raw,20,{},v2);
    require(one.copies.size()==1&&one.controller_resets.size()==1&&one.copies[0].ordinal==one.events[1].event.ordinal&&one.events[1].value==one.controller_resets[0].default_value,"first derived event may be empty DIFF; copy happens before qualification");
    Database fdb(first_raw);auto fi=selection(fdb,20);auto fe=fdb.events(fi);auto bad_default=clone(one.events[1].value);
    bad_default->controller_default_reset.reset();
    rejects([&]{decode_empty_controller_diff_static_v2(fdb,fe[1],bad_default);},"unsupported_empty_controller_diff");
    ControllerFixture repeated;repeated.controller();repeated.empty_diff();repeated.empty_diff();auto rr=repeated.build();auto eof=evaluate(rr,20,{},v2);
    require(eof.controller_resets.size()==1&&!eof.controller_resets[0].copy.ordinal&&eof.controller_resets[0].source_value==eof.events[0].value,"EOF copy after repeated DIFF sees unchanged original basis");
    // EOF-created marker cannot be supplied as an earlier event's prior basis.
    Database edb(rr);auto ei=selection(edb,20);auto ee=edb.events(ei);
    rejects([&]{decode_empty_controller_diff_static_v2(edb,ee[1],eof.controller_resets[0].default_value);},"unsupported_empty_controller_diff");
}
}
int main() {try {finite_codec();invalid_profiles();seam_and_serializer_guards();copy_reset_and_order();old_strict_and_generic_guards();diff_v2_codec();diff_v2_negative();diff_v2_chronology();std::cout<<"PASS "<<controls<<" empty controller controls\n";return 0;}catch(const std::exception& e){std::cerr<<"FAIL empty controller after "<<controls<<": "<<e.what()<<'\n';return 1;}}
