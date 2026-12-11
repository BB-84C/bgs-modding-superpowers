#include "directory_metadata_fixture.hpp"
#include "bgs_scene/lit_asset.hpp"
#include <iostream>

using namespace directory_fixture;
namespace {
size_t controls=0;
void require(bool ok,const char* why) {++controls;if(!ok)throw std::runtime_error(why);}
template<class F> void rejects(F&& fn,std::string_view code) {
    try {fn();}catch(const Error& e) {require(e.code()==code,"unexpected rejection code");return;}
    throw std::runtime_error("invalid directory/control accepted");
}
void reject_profile(DirectoryFixture& f) {
    auto raw=f.build();
    rejects([&]{inspect_starfield_material(raw,query);},"unsupported_directory_metadata");
    rejects([&]{project_starfield_base_map(raw,query,context());},"unsupported_directory_metadata");
}
void export_without_unqualified_map_payload() {
    DirectoryFixture f;f.map.resize(12);replace_word(f.map,0,0xffffff01U);
    replace_word(f.map,4,0xffffff01U);replace_word(f.map,8,0);f.add();
    const auto raw=f.build();
    rejects([&]{inspect_starfield_material(raw,query);},"unsupported_directory_metadata");
    const StarfieldLitMaterialRequest req{std::string(query),context()};
    std::shared_ptr<Database> cache;
    const auto values=detail::project_starfield_object_surface_materials_cached(raw,std::span(&req,1),cache);
    const auto& out=std::get<StarfieldLitMaterial>(values.at(0));
    require(!out.occluder_only&&out.bindings[0].kind==LitBindingKind::texture&&
        out.bindings[0].logical_path=="textures/tests/diffuse.dds","unqualified MAPC preserves authored Layer0 DDS");
    require(out.degradation_reason=="unsupported_directory_metadata:MAPC headers must be String/<ref>",
        "include exact omitted MAPC validation in degraded receipt");
}
void rejection_context() {
    DirectoryFixture f;f.user_tag="USRD";f.add();auto raw=f.build();
    try {inspect_starfield_material(raw,query);}
    catch(const Error& e) {
        auto c=e.context().dump();
        require(e.code()=="unsupported_directory_metadata"&&c.find(raw.source.sha256)!=std::string::npos,"profile error preserves actual CDB identity");
        for(auto field:{"profile","db_id","root_ordinal","tag","header_offset","payload_bytes","failed_range","reason"})
            require(c.find(std::string("\"")+field+"\"")!=std::string::npos,"profile rejection missing actionable context");
        return;
    }
    throw std::runtime_error("USRD accepted without context error");
}
void accepted_profile() {
    for(auto [bytes,count]:std::vector<std::pair<size_t,uint32_t>>{{60,1},{64,1},{64,1},{132,2}}) {
        DirectoryFixture f;f.map.resize(bytes,0xe3);replace_word(f.map,8,count);f.add();
        auto raw=f.build();Database db(raw);std::set<uint32_t> ids;db.add_bases(100,ids);
        auto events=db.events(ids);auto r=replay(db,ids,events);
        auto event=std::find_if(events.begin(),events.end(),[&](const Event& e){return e.ref==f.component;});
        require(event!=events.end()&&!event->ignored,"directory is a valid structural event, not source ignored");
        const auto& c=component_at(r,100,"BSBind::DirectoryComponent");
        require(c.value&&c.value->kind=="opaque-directory"&&c.value->state=="qualified-directory-opaque"&&!c.payload_skipped,"opaque marker is neither typed null nor ordinary consumer skip");
        require(c.value->children.empty(),"Directory type ref is not decoded as DB object link");
        auto projected=graph(db,r,100);
        require(std::none_of(projected.links.begin(),projected.links.end(),[](const Link& l){return l.name==directory_component;}),"Directory ref never enters DB object graph");
        require(r.directory_events.size()==1&&r.dispositions.at(event->ordinal)==PayloadDisposition::directory_opaque,"actual replay disposition retained");
        require(std::none_of(r.events.begin(),r.events.end(),[&](const Decoded& d){return d.event.ordinal==event->ordinal;}),"opaque event does not pad typed events or tokens");
        auto selective=replay(db,ids,events,[](const Event&){return false;});
        require(selective.directory_events.size()==1&&selective.dispositions.at(event->ordinal)==PayloadDisposition::directory_opaque,"qualification precedes ordinary selective consumer skip");
        auto value=value_json(db,c.value).dump();
        require(value.find("\"value_bits\"")==std::string::npos&&value.find("\"value\":0")==std::string::npos,"no fabricated scalar/default value");
        require(value.find(raw.source.sha256)!=std::string::npos&&value.find(db.hex(db.chunks[event->ordinal+2].payload(),bytes))!=std::string::npos,"full raw bytes and source identity retained");
        const auto& map_chunk=db.chunks[event->ordinal+2];
        require(value.find(sha256(std::span<const uint8_t>(raw.bytes.data()+map_chunk.payload(),bytes)))!=std::string::npos,"retained raw MAPC range digest matches source bytes");
        auto inspection=inspect_starfield_material(raw,query).dump();
        require(inspection.find("qualified-directory-opaque")!=std::string::npos&&inspection.find("\"directory_metadata_events\"")!=std::string::npos,"public inspect reports qualified opaque disposition");
        auto out=project_starfield_base_map(raw,query,context());
        require(out.material.diffuse_logical=="textures/tests/diffuse.dds"&&out.material.alpha==1,"metadata does not alter checked diffuse/alpha");
        require(out.evidence.dump().find("reference handler no-op")!=std::string::npos,"baseMap reports reference handler no-op, not engine behavior");
        require(out.evidence.dump().find("qualified-directory-opaque")!=std::string::npos,"baseMap unconsumed evidence uses actual replay result");
    }
    DirectoryFixture shifted(false,false,false,173);shifted.add();auto raw=shifted.build();
    require(project_starfield_base_map(raw,query,context()).material.diffuse_logical=="textures/tests/diffuse.dds","renumbered dynamic class refs accepted");
    // Opaque body bytes are intentionally not a plausible decoded map. Envelope
    // qualification must not pretend to traverse/validate entries or their hash.
    DirectoryFixture body;body.user[12]^=0xff;body.map.back()^=0xff;body.add();raw=body.build();
    require(!inspect_starfield_material(raw,query).dump().empty(),"opaque body retained without invented element semantics");
    DirectoryFixture envelope;replace_word(envelope.map,8,8);envelope.add();raw=envelope.build();
    require(evaluate(raw).directory_events.size()==1,"count at necessary byte-envelope upper bound accepted without element decode");
    DirectoryFixture boundary;boundary.map.resize(max_directory_event_bytes-55,0xcd);boundary.add();raw=boundary.build();
    require(evaluate(raw).directory_events.size()==1,"exact 64 KiB root plus aux raw-range budget accepted");
    DirectoryFixture no_metadata;auto plain_raw=no_metadata.build();auto plain=evaluate(plain_raw);
    no_metadata.add();raw=no_metadata.build();auto metadata=evaluate(raw);
    size_t plain_tokens=0,metadata_tokens=0;for(const auto& d:plain.events)plain_tokens+=d.tokens.size();for(const auto& d:metadata.events)metadata_tokens+=d.tokens.size();
    require(plain.events.size()==metadata.events.size()&&plain_tokens==metadata_tokens,"metadata neither pads decoded event count nor token count");
}
void malformed_profiles() {
    {DirectoryFixture f;replace_word(f.schema(f.component),4,1);f.add();reject_profile(f);}
    {DirectoryFixture f;replace_word(f.schema(f.component),8,4,2);f.add();reject_profile(f);}
    {DirectoryFixture f;replace_word(f.schema(f.component),12,f.t.f.str("other"));f.add();reject_profile(f);}
    {DirectoryFixture f;replace_word(f.schema(f.component),16,0xffffff0dU);f.add();reject_profile(f);}
    {DirectoryFixture f;replace_word(f.schema(f.directory),4,1);f.add();reject_profile(f);}
    {DirectoryFixture f;replace_word(f.schema(f.directory),8,0,2);f.add();reject_profile(f);}
    for(size_t i=0;i<3;++i) {
        DirectoryFixture f;replace_word(f.schema(f.directory),12+i*12,f.t.f.str("other"));f.add();reject_profile(f);
        DirectoryFixture g;replace_word(g.schema(g.directory),16+i*12,0xffffff0dU);g.add();reject_profile(g);
    }
    {DirectoryFixture f;f.schema(f.directory).resize(36);replace_word(f.schema(f.directory),10,2,2);f.add();reject_profile(f);}
    {DirectoryFixture f;f.add(100,1);reject_profile(f);}
    {DirectoryFixture f;f.root_tag="DIFF";f.add();reject_profile(f);}
    {DirectoryFixture f;f.target_type=0xffffff01U;f.add();reject_profile(f);}
    {DirectoryFixture f;f.target_type=f.component;f.add();reject_profile(f);}
    {DirectoryFixture f;f.add();f.t.entries.back().bytes={0};reject_profile(f);}
    {DirectoryFixture f;f.user_tag="USRD";f.add();reject_profile(f);}
    {DirectoryFixture f;f.map_tag="LIST";f.add();reject_profile(f);}
    {DirectoryFixture f;f.extra_aux=true;f.add();reject_profile(f);}
    {DirectoryFixture f;f.missing_aux=true;f.add();reject_profile(f);}
    for(size_t n:{size_t(0),size_t(8),size_t(22),size_t(24)}) {DirectoryFixture f;f.user.resize(n);f.add();reject_profile(f);}
    for(size_t at:{size_t(0),size_t(4)}) {DirectoryFixture f;replace_word(f.user,at,f.component);f.add();reject_profile(f);}
    for(size_t n:{size_t(0),size_t(4),size_t(8),size_t(11),size_t(12)}) {DirectoryFixture f;f.map.resize(n);f.add();reject_profile(f);}
    for(uint32_t count:{0U,0xffffffffU,9U,32768U}) {DirectoryFixture f;replace_word(f.map,8,count);f.add();reject_profile(f);}
    {DirectoryFixture f;f.map.resize(64);replace_word(f.map,8,9);f.add();reject_profile(f);}
    {DirectoryFixture f;f.map.resize(132);replace_word(f.map,8,21);f.add();reject_profile(f);}
    for(size_t at:{size_t(0),size_t(4)}) {DirectoryFixture f;replace_word(f.map,at,0xffffff04U);f.add();reject_profile(f);}
    {DirectoryFixture f;f.map.resize(65536);f.add();reject_profile(f);}
    {DirectoryFixture f;f.map.resize(max_directory_event_bytes-54);f.add();reject_profile(f);}
    // Direct seam checks of forged event ranges/declaration order. Public CDB
    // parsing separately checks physical chunks, so these cannot be constructed
    // by merely changing an auxiliary's count and relying on that as a range.
    DirectoryFixture f;f.add();auto raw=f.build();Database db(raw);std::set<uint32_t> ids;db.add_bases(100,ids);auto events=db.events(ids);
    auto it=std::find_if(events.begin(),events.end(),[&](const Event& e){return e.ref==f.component;});
    auto original=*it;it->auxiliary[0]=db.chunks.size();
    rejects([&]{replay(db,ids,events);},"unsupported_directory_metadata");*it=original;
    auto original_chunk=db.chunks[it->ordinal+2];db.chunks[it->ordinal+2].size=raw.bytes.size();
    rejects([&]{replay(db,ids,events);},"unsupported_directory_metadata");db.chunks[it->ordinal+2]=original_chunk;
    db.classes.at("BSBind::Directory").offset=db.chunks[it->ordinal].offset;
    rejects([&]{replay(db,ids,events);},"unsupported_directory_metadata");
    DirectoryFixture aggregate;aggregate.map.resize(64000,0xad);for(size_t i=0;i<66;++i)aggregate.add();raw=aggregate.build();
    rejects([&]{evaluate(raw);},"unsupported_directory_metadata");
}
DirectoryFixture timing(bool initial,bool late) {
    DirectoryFixture f(true,false,true);
    auto& t=f.t;t.entries.erase(std::remove_if(t.entries.begin(),t.entries.end(),[](const Tiny::Entry& e){return e.db==105;}),t.entries.end());
    t.bool_value(91,initial);f.add(105);t.bool_value(91,late);t.add(105,t.blend_mode,string("Linear"));t.shader_value();return f;
}
void structural_order_and_inheritance() {
    auto f=timing(false,true);auto raw=f.build();Database db(raw);std::set<uint32_t> ids;db.add_bases(105,ids);auto events=db.events(ids);auto r=replay(db,ids,events);
    const auto& value=component_at(r,105,"BSMaterial::ParamBool").value;
    require(value&&!std::get<bool>(value->children[0]->scalar),"first derived Directory event snapshots initial false before late base true");
    auto first=std::find_if(events.begin(),events.end(),[](const Event& e){return e.db==105;});
    require(first!=events.end()&&first->name=="BSBind::DirectoryComponent"&&!r.copies.empty()&&r.copies.front().ordinal==first->ordinal,"copyBase runs at Directory ordinal");
    require(r.states.at(105).allocation_base==91&&r.states.at(105).native_base==2,"native and allocation bases remain distinct");
    const auto& components=r.states.at(105).components;
    require(components.size()==3&&components[0].name=="BSMaterial::ParamBool"&&components[1].name=="BSBind::DirectoryComponent"&&components[2].name=="BSMaterial::BlendModeComponent","base copy then metadata insertion then normal component insertion");
    // Explicit counterfactual: source-ignoring Directory delays the first base
    // copy until BlendMode. The late true value must then differ. This guard
    // distinguishes structural replay from a payload-only skip/no-op.
    auto mutant=events;for(auto& e:mutant)if(e.name=="BSBind::DirectoryComponent")e.ignored=true;
    auto wrong=replay(db,ids,mutant);
    require(std::get<bool>(component_at(wrong,105,"BSMaterial::ParamBool").value->children[0]->scalar),"counterfactual ignored Directory changes snapshot, not equivalent");
    require(wrong.copies.front().ordinal!=r.copies.front().ordinal,"counterfactual exposes incorrect base-copy timing");
    require(project_starfield_base_map(raw,query,context()).material.diffuse_logical=="textures/tests/diffuse.dds","public baseMap honors early false snapshot");
    auto inverse=timing(true,false);raw=inverse.build();rejects([&]{project_starfield_base_map(raw,query,context());},"unsupported_starfield_base_map");

    DirectoryFixture inherited(false,true);inherited.t.entries.insert(inherited.t.entries.begin(),{90,0,inherited.component,{},false});inherited.t.entries.insert(inherited.t.entries.begin(),{90,0,inherited.component,{},false});
    inherited.add();inherited.t.bool_value(100,true);raw=inherited.build();r=evaluate(raw);
    const auto& metadata=component_at(r,100,"BSBind::DirectoryComponent");
    require(metadata.value&&metadata.value->history.size()==3&&metadata.ordinals.size()==3,"inherited opaque same-key updates retain history and ordinals");
    require(metadata.value->history.back().previous.has_value()&&!metadata.value->history.back().prior_inheritance.empty(),"opaque update preserves previous origin and inherited copy provenance");
    require(component_at(r,100,"BSMaterial::ParamBool").value->kind=="class","subsequent normal event is not poisoned by opaque state");
    auto out=project_starfield_base_map(raw,query,context());require(out.material.two_sided,"normal root bool remains effective after metadata");
}
void old_guards_and_unclassified() {
    {DirectoryFixture f;auto unknown=f.t.f.cls("BSBind::FutureComponent",{});f.t.add(100,unknown,{});auto raw=f.build();rejects([&]{inspect_starfield_material(raw,query);},"unsupported_source_vocabulary");rejects([&]{project_starfield_base_map(raw,query,context());},"unsupported_source_vocabulary");}
    {DirectoryFixture f;f.t.add(100,f.directory,{});auto raw=f.build();rejects([&]{inspect_starfield_material(raw,query);},"unsupported_selected_type");rejects([&]{project_starfield_base_map(raw,query,context());},"unsupported_selected_type");}
    for(uint32_t type:{0xffffff03U,0xffffff04U}) {DirectoryFixture f;auto ref=f.t.f.cls("BSMaterial::EmittanceSettings",{{"Value",type}});f.t.add(100,ref,word(0));auto raw=f.build();rejects([&]{inspect_starfield_material(raw,query);},"unsupported_selected_type");rejects([&]{project_starfield_base_map(raw,query,context());},"unsupported_selected_type");}
    {DirectoryFixture f;f.add();f.t.add(100,f.t.controller,{});auto raw=f.build();rejects([&]{project_starfield_base_map(raw,query,context());},"unsupported_selected_type");}
    {DirectoryFixture f;auto ref=f.t.f.cls("BSMaterial::EmittanceSettings",{},4);f.t.add(100,ref,{});auto raw=f.build();rejects([&]{inspect_starfield_material(raw,query);},"unsupported_selected_type");rejects([&]{project_starfield_base_map(raw,query,context());},"unsupported_selected_type");}
    {DirectoryFixture f;auto unknown=f.t.f.cls("BSBind::FutureValue",{});auto ref=f.t.f.cls("BSMaterial::EmittanceSettings",{{"Value",unknown}});f.t.add(100,ref,{});auto raw=f.build();rejects([&]{inspect_starfield_material(raw,query);},"unsupported_source_vocabulary");rejects([&]{project_starfield_base_map(raw,query,context());},"unsupported_source_vocabulary");}
    {DirectoryFixture f;f.add();f.t.add(102,f.t.color,floats({0.2f,0.3f,0.4f,0.5f}));auto raw=f.build();rejects([&]{project_starfield_base_map(raw,query,context());},"unsupported_starfield_base_map");}
    {DirectoryFixture f;f.add();f.t.add(103,f.t.texture,string(""));auto raw=f.build();rejects([&]{project_starfield_base_map(raw,query,context());},"unsupported_starfield_base_map");}
    {DirectoryFixture f;f.add();f.t.shader_value("Invisible");auto raw=f.build();rejects([&]{project_starfield_base_map(raw,query,context());},"unsupported_starfield_base_map");}
    // No blanket new output fields on the preexisting successful population.
    auto plain=minimal();auto s=inspect_starfield_material(plain,query).dump();
    require(s.find("directory_metadata_events")==std::string::npos&&s.find("directory_opaque_event_count")==std::string::npos,"unaffected inspection has no new empty fields");
}
}
int main() {try {accepted_profile();malformed_profiles();export_without_unqualified_map_payload();rejection_context();structural_order_and_inheritance();old_guards_and_unclassified();std::cout<<"PASS "<<controls<<" directory metadata controls\n";return 0;}catch(const std::exception& e){std::cerr<<"FAIL directory metadata after "<<controls<<": "<<e.what()<<'\n';return 1;}}
