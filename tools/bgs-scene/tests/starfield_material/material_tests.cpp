#include "fixture.hpp"
#include <cmath>
#include <iostream>

using namespace fixture;
namespace {
size_t assertions=0;
void require(bool ok,const char* what) {++assertions;if(!ok)throw std::runtime_error(what);}
template<class F> void fails(F fn,std::string_view code) {try{fn();}catch(const Error& e){require(e.code()==code,"wrong failure classification");return;}throw std::runtime_error("expected failure did not occur");}
const Node& value(const Replay& r,uint32_t id,size_t component=0) {return r.states.at(id).components.at(component).value;}
void basic() {
    auto file=minimal();Database db(file);require(db.chunks.back().end()==file.bytes.size(),"raw EOF");require(db.type(2)=="LayeredMaterial","terminal type");
    require(resource_id("MATERIALS\\tests\\NATIVE.MAT")==resource_id(query),"full normalized identity");
    require(resource_id("materials/other/native.mat")!=resource_id(query),"directory in identity");
    auto j=inspect_starfield_material(file,query).dump();require(!j.empty(),"public API");
    fails([&]{inspect_starfield_material(file,"../native.mat");},"unsafe_path");
    fails([&]{inspect_starfield_material(file,"materials/missing.mat");},"material_not_found");
    auto version=file;version.bytes[8]=5;fails([&]{Database x(version);},"unsupported_cdb_version");
    auto count=file;count.bytes[12]++;fails([&]{Database x(count);},"malformed_cdb");
    auto tail=file;tail.bytes.push_back(0);fails([&]{Database x(tail);},"malformed_cdb");
    auto truncated=file;truncated.bytes.pop_back();fails([&]{Database x(truncated);},"malformed_cdb");
    fails([&]{db.resolve(0x100000);},"bad_reference");
    fails([&]{db.integer(0,9,file.bytes.size());},"malformed_cdb");
    auto badref=file;auto& c=db.chunks.back();for(size_t i=0;i<4;++i)badref.bytes[c.payload()+i]=0xee;
    fails([&]{Database x(badref);x.events({2});},"bad_reference");
}
void material_identity_index_parity() {
    constexpr std::string_view alias="materials/other/native.mat",wrong="materials/tests/blender.mat",duplicate="materials/tests/duplicate.mat";
    Fixture f;f.indices();f.list(object_info,{
        Fixture::object(terminal(),1),Fixture::object(terminal(0x8ebe84ff),2),
        Fixture::object(resource_id(query),3,1),Fixture::object(resource_id(alias),8,1),
        Fixture::object(resource_id(wrong),21,2),Fixture::object(resource_id(duplicate),22,1),
        Fixture::object(resource_id(duplicate),33,2),Fixture::object(resource_id("materials/tests/native.dds"),36,1)});
    auto file=f.build();Database db(file);
    for(bool indexed:{false,true}) {
        if(indexed){db.index_material_identities();db.index_material_identities();}
        require(find_material_target(db,query)==3,"look up the full .mat identity despite same-name DDS");
        require(find_material_target(db,alias)==8,"retain directory identity for a same-basename .mat");
        fails([&]{find_material_target(db,duplicate);},"ambiguous_material");
        fails([&]{find_material_target(db,wrong);},"unsupported_material_type");
        fails([&]{find_material_target(db,"materials/tests/missing.mat");},"material_not_found");
    }
}
void ordered() {
    Fixture f;f.indices();auto cls=f.cls("BSMaterial::Color",{{"x",0xffffff11},{"y",0xffffff10},{"empty",0xffffff02}});
    f.list(object_info,{Fixture::object(terminal(),1),Fixture::object(resource_id(query),2,1),Fixture::object({10,20,30},3,2)});
    f.components({{2,0},{3,0},{2,0}});
    Bytes first;put(first,std::bit_cast<uint32_t>(1.f));put(first,2,1);put(first,0,2);f.event(cls,first);
    Bytes diff;put(diff,0,2);put(diff,std::bit_cast<uint32_t>(0.f));put(diff,0xffff,2);f.event(cls,diff,true);
    Bytes late;put(late,1,2);put(late,0,1);put(late,0xffff,2);f.event(cls,late,true);
    // Same fixture must not be moved after Database binds its FileData reference.
    auto file=f.build();Database db(file);auto events=db.events({1,2,3});auto r=replay(db,{1,2,3},events);
    auto base=value(r,2),derived=value(r,3);
    require(std::get<double>(derived->children[0]->scalar)==0,"local zero replaces inherited one");
    require(std::get<bool>(derived->children[1]->scalar)&&derived->children[1]->bits==2,"raw bool 2 and base copy before override");
    require(!std::get<bool>(base->children[1]->scalar),"late base local false");
    require(std::get<std::string>(derived->children[2]->scalar).empty(),"observed empty String");
    require(derived->children[1]->inheritance.size()==1,"inherited leaf lineage");
    require(derived->children[0]->inheritance.empty()&&!derived->children[0]->history.back().prior_inheritance.empty(),"overwritten leaf prior inheritance history");
    require(base->children[1]->bits==0&&derived->children[1]->bits==2,"base value deep copy");
    require(r.states.at(3).allocation_base==2&&r.states.at(3).native_base==1,"allocation/native bases separate");
    require(r.events[1].tokens.front().offset==db.chunks[events[1].ordinal].payload(),"root token offset");
    Fixture empty;empty.indices();auto c=empty.cls("BSMaterial::Color",{{"x",0xffffff11},{"y",0xffffff11}});
    empty.list(object_info,{Fixture::object(terminal(),1)});empty.components({{1,0}});empty.event(c,word(0xffff,2),true);
    auto ef=empty.build();Database ed(ef);auto er=replay(ed,{1},ed.events({1}));require(!value(er,1)->children[0]&&!value(er,1)->children[1],"empty DIFF keeps null children, not constructors");
}
void epochs_and_allocation() {
    Fixture f;f.indices(true);auto c=f.cls("BSMaterial::Channel",{{"x",0xffffff0d}});auto ignored=0xffffff0dU;
    f.event(c,word(999)); // unpaired root cannot consume component ID
    f.list(object_info,{Fixture::object(terminal(),1,0,true),Fixture::object(resource_id(query),2,3,true,{1,2,3}),Fixture::object({5,6,7},3,1,true)});
    f.components({{2,0}});f.event(c,word(11));f.components({{3,0}});f.event(c,word(22));
    f.components({{2,0}});f.event(ignored,word(99));
    auto file=f.build();Database db(file);auto es=db.events({1,2,3});require(es.size()==3&&db.unpaired==1,"unpaired early root");
    require(es[0].db==2&&es[1].db==2&&es[2].db==2,"epoch appended vector prefix");
    require(es[2].ignored,"intrinsic source type skipped without naive zip");auto r=replay(db,{1,2,3},es);
    require(std::get<uint64_t>(value(r,2)->children[0]->scalar)==22,"prefix event actually applied");
    require(db.objects[2].stride==33&&db.objects[2].raw_base==3&&db.objects[2].base==0,"late base must remain unresolved");
    require(db.objects[2].parent_identity==Identity{1,2,3},"33-byte parent identity");
    Fixture self;self.indices();self.list(object_info,{Fixture::object(terminal(),1,1)});auto sf=self.build();Database sd(sf);fails([&]{sd.chain(1);},"base_cycle");
    Fixture cycle;cycle.indices();cycle.list(object_info,{Fixture::object(terminal(),1),Fixture::object({3,2,1},2)});Bytes a=word(2);put(a,1);put(a,0);Bytes b=word(1);put(b,2);put(b,0);cycle.list(edge_info,{a,b});auto cf=cycle.build();Database cd(cf);fails([&]{cd.subtree(1);},"containment_cycle");
}
void indexed_event_parity() {
    Fixture f;f.indices();const auto known=f.cls("BSMaterial::Channel",{{"x",0xffffff0d}});
    const auto unknown=f.cls("NotInPinnedVocabulary",{});
    f.event(known,word(93)); // unpaired
    f.components({{2,0}});f.event(known,word(99)); // paired before allocation: ignored
    f.body.emplace_back("USER",word(7));
    f.list(object_info,{Fixture::object(terminal(),1),Fixture::object(resource_id(query),2,1),Fixture::object({1,2,3},3)});
    f.components({{1,8},{3,9}});
    f.event(known,word(10),true); // epoch resets into the appended prefix: db=2
    f.body.emplace_back("USER",word(8));f.body.emplace_back("LIST",Bytes{});
    f.event(known,word(12)); // db=1, before the next component epoch
    f.components({{3,0},{3,2},{3,3}});
    f.event(0xffffff0dU,word(1)); // intrinsic ignored (db=2)
    f.event(known,word(7)); f.event(unknown,{}); // db=3 fails only when selected
    auto bytes=f.build();Database scan(bytes),indexed(bytes);
    for(const auto& ids:{std::set<uint32_t>{2},std::set<uint32_t>{},std::set<uint32_t>{1},std::set<uint32_t>{1,2},std::set<uint32_t>{2}}) {
        require(indexed.events(ids)==scan.scan_events(ids),"indexed events preserve ordering, offsets, epochs and auxiliaries");
        require(indexed.paired==scan.paired&&indexed.unpaired==scan.unpaired&&indexed.epochs==scan.epochs,
                "indexed queries preserve global census");
    }
    fails([&]{indexed.events({1,2,3});},"unsupported_source_vocabulary");
    require(indexed.events({2})==scan.scan_events({2}),"a rejected selection does not poison next query");
}
void scalars_and_defensive() {
    Fixture f;f.indices();auto c=f.cls("BSMaterial::Color",{{"s",0xffffff02},{"b",0xffffff10},{"f",0xffffff11},{"d",0xffffff12},{"signed",0xffffff08},{"ref",0xffffff05}});
    f.list(object_info,{Fixture::object(terminal(),1)});f.components({{1,0}});Bytes b;put(b,5,2);b.insert(b.end(),{'A',0,'B',0xff,0});put(b,2,1);put(b,0x7fc00001);put(b,0xfff0000000000000ULL,8);put(b,0xff,1);put(b,0xffffff0d);put(b,0);f.event(c,b);
    auto file=f.build();Database db(file);auto r=replay(db,{1},db.events({1}));auto n=value(r,1);
    require(n->children[0]->bytes==std::string("A\0B\xff\0",5)&&n->children[0]->c_string=="A"&&n->children[0]->trailing_nul,"String raw bytes/NUL/C-string");
    require(n->children[1]->bits==2&&std::get<bool>(n->children[1]->scalar),"raw bool nonzero");
    require(n->children[2]->nonfinite=="nan"&&n->children[2]->bits==0x7fc00001,"float NaN payload");
    require(n->children[3]->nonfinite=="negative_infinity","double nonfinite");
    require(std::get<int64_t>(n->children[4]->scalar)==-1,"signed i8");
    require(n->children[5]->kind=="ref"&&n->children[5]->children[0]->bits==0,"typed reference raw zero");
    require(is_valid_utf8(value_json(db,n).dump()),"legal UTF-8 JSON/nonfinite states");
    auto truncated=file;truncated.bytes.pop_back();fails([&]{Database x(truncated);},"malformed_cdb");
    auto unsupported=[&](uint32_t t,uint16_t flags) {Fixture u;u.indices();auto ref=u.cls("BSMaterial::Color",{{"x",t}},flags);u.list(object_info,{Fixture::object(terminal(),1)});u.components({{1,0}});u.event(ref,{});auto uf=u.build();Database ud(uf);replay(ud,{1},ud.events({1}));};
    fails([&]{unsupported(0xffffff03,0);},"unsupported_selected_type");fails([&]{unsupported(0xffffff0d,4);},"unsupported_selected_type");
    Fixture recursive;recursive.indices();auto ref=recursive.str("BSMaterial::Color");recursive.cls("BSMaterial::Color",{{"self",ref}});recursive.list(object_info,{Fixture::object(terminal(),1)});recursive.components({{1,0}});recursive.event(ref,{});auto rf=recursive.build();Database rd(rf);fails([&]{replay(rd,{1},rd.events({1}));},"cdb_budget");
    Fixture unknown;unknown.indices();auto un=unknown.cls("NotInPinnedVocabulary",{});unknown.list(object_info,{Fixture::object(terminal(),1)});unknown.components({{1,0}});unknown.event(un,{});auto uf=unknown.build();Database ud(uf);fails([&]{ud.events({1});},"unsupported_source_vocabulary");
}
void typed_links() {
    Fixture f;f.indices();auto id=f.cls("BSComponentDB2::ID",{{"ID",0xffffff0d}});auto link=f.cls("BSMaterial::LayerID",{{"Layer",id}});
    f.list(object_info,{Fixture::object(terminal(),1),Fixture::object(resource_id(query),2,1),Fixture::object(terminal(0x574a4cf3),3),Fixture::object({9,8,7},4,3)});
    f.components({{2,0},{2,1}});Bytes b;put(b,0,2);put(b,0,2);put(b,4);put(b,0xffff,2);put(b,0xffff,2);f.event(link,b,true);Bytes zero;put(zero,0,2);put(zero,0,2);put(zero,0);put(zero,0xffff,2);put(zero,0xffff,2);f.event(link,zero,true);
    auto file=f.build();Database db(file);auto r=replay(db,{1,2},db.events({1,2}));auto g=graph(db,r,2);
    require(g.links.size()==2&&g.links[0].target==4&&g.links[1].status=="null"&&g.needed.contains(4),"typed closure and observed zero link");
    auto wrong=file;auto es=db.events({1,2});auto first=es.front().ordinal;wrong.bytes[db.chunks[first].payload()+8]=1;Database wd(wrong);auto wr=replay(wd,{1,2},wd.events({1,2}));fails([&]{graph(wd,wr,2);},"bad_typed_link");
    auto malformed=file;malformed.bytes[db.chunks[first].payload()+4]=9;Database md(malformed);fails([&]{replay(md,{1,2},md.events({1,2}));},"malformed_cdb");
}
void derived() {
    require(texture_path("").empty(),"empty path remains empty");
    require(texture_path("C:\\Data\\TEXTURES\\A.PNG")=="textures/a.png.dds","source boundary and suffix append");
    require(texture_path("mytextures/a.dds")=="textures/mytextures/a.dds","prefix component boundary");
    require(texture_path(std::string("a\0b",3))=="textures/a.dds","source C-string");
    require(texture_path("Data/x")=="textures/data/x.dds","no blind Data removal");
    require(packed_color({1,0,0,1})==0xff0000ff,"packed bit order");
    require(packed_color({-1,2,0.5f,0})==0x0080ff00,"clamp and nearest-even");
    require((packed_color({0.5f/255.f,1.5f/255.f,2.5f/255.f,0})&0xffffff)==0x020200,"nearest even half ties");
    fails([&]{packed_color({NAN,0,0,0});},"nonfinite_projection");
}
void additional_boundaries() {
    Fixture f;f.indices();auto c=f.cls("BSMaterial::Channel",{{"x",0xffffff0d}});
    f.components({{2,0}});f.event(c,word(99)); // Has an epoch, but object not allocated yet.
    f.list(object_info,{Fixture::object(terminal(),1),Fixture::object(resource_id(query),2,1)});
    f.components({{2,0}});f.event(c,word(7));
    auto file=f.build();Database db(file);auto es=db.events({1,2});require(es.size()==2&&es[0].ignored&&!es[1].ignored,"event object availability is source ordered");
    auto r=replay(db,{1,2},es);require(std::get<uint64_t>(value(r,2)->children[0]->scalar)==7,"early ignored payload not applied");
    Fixture bad;bad.indices();bad.list(object_info,{Fixture::object(terminal(),0x7fffff)});auto bf=bad.build();fails([&]{Database x(bf);},"cdb_budget");
    Fixture duplicate;duplicate.indices();duplicate.list(object_info,{Fixture::object(terminal(),1),Fixture::object({1,2,3},1)});auto df=duplicate.build();fails([&]{Database x(df);},"malformed_cdb");
    Fixture stride;stride.indices();stride.list(object_info,{Fixture::object(terminal(),1,true,true)});auto sf=stride.build();fails([&]{Database x(sf);},"malformed_cdb");
    Fixture aux;aux.indices();auto ac=aux.cls("BSMaterial::Channel",{{"x",0xffffff0d}});aux.list(object_info,{Fixture::object(terminal(),1)});aux.components({{1,0}});aux.event(ac,word(1));aux.body.emplace_back("USER",word(1));auto af=aux.build();Database ad(af);fails([&]{replay(ad,{1},ad.events({1}));},"unsupported_selected_payload");
    Fixture leftover;leftover.indices();auto lc=leftover.cls("BSMaterial::Channel",{{"x",0xffffff0d}});leftover.list(object_info,{Fixture::object(terminal(),1)});leftover.components({{1,0}});Bytes too_much=word(1);put(too_much,9);leftover.event(lc,too_much);auto lf=leftover.build();Database ld(lf);fails([&]{replay(ld,{1},ld.events({1}));},"unsupported_selected_payload");
    Fixture ref;ref.indices();auto rc=ref.cls("BSMaterial::Channel",{{"ref",0xffffff05}});ref.list(object_info,{Fixture::object(terminal(),1)});ref.components({{1,0}});ref.event(rc,word(0xffeeee));auto rr=ref.build();Database rdb(rr);fails([&]{replay(rdb,{1},rdb.events({1}));},"bad_reference");
    // Public API must grow the initial containment/base selection by typed IDs.
    Fixture lazy;lazy.indices();auto id=lazy.cls("BSComponentDB2::ID",{{"ID",0xffffff0d}});auto layer=lazy.cls("BSMaterial::LayerID",{{"ID",id}});
    lazy.list(object_info,{Fixture::object(terminal(),1),Fixture::object(resource_id(query),2,1),Fixture::object(terminal(0x574a4cf3),3),Fixture::object({9,8,7},4,3)});lazy.components({{2,0}});lazy.event(layer,word(4));
    auto output=inspect_starfield_material(lazy.build(),query).dump();require(output.find("\"selected_object_count\":4")!=std::string::npos,"public lazy typed dependency closure");
    Node heavy=std::make_shared<Value>();heavy->bytes.resize(16000016);fails([&]{retained_units(heavy);},"cdb_budget");
}
}
int main(){try{basic();material_identity_index_parity();ordered();epochs_and_allocation();indexed_event_parity();scalars_and_defensive();typed_links();derived();additional_boundaries();std::cout<<"PASS "<<assertions<<" semantic assertions\n";return 0;}catch(const std::exception& e){std::cerr<<"FAIL after "<<assertions<<": "<<e.what()<<'\n';return 1;}}
