#include "internal.hpp"
#include <algorithm>
#include <span>

namespace bgs::scene::sfmat {
namespace {
constexpr std::string_view profile="empty-controller-static-v1";
constexpr std::string_view component_name="BSBind::ControllerComponent",target_name="BSBind::Controllers";
constexpr std::string_view reference="NifSkope 380631a408c54f82bfbd70786c75e8bfa4945ecb";
bool same_copy(const Copy& a,const Copy& b) {
    return a.db==b.db&&a.from==b.from&&a.new_base==b.new_base&&a.ordinal==b.ordinal;
}
bool same_data(const EmptyControllerData& a,const EmptyControllerData& b) {
    return a.target_type_ref==b.target_type_ref&&a.list_element_type_ref==b.list_element_type_ref&&
        a.mapping_count==b.mapping_count&&a.random_offset==b.random_offset&&a.list_ordinal==b.list_ordinal;
}
}
Decoded decode_empty_controller_static(const Database& db,const Event& e,const Node& old) {
    auto need=[&](bool ok,std::string_view reason) {
        if(ok)return;
        auto context=payload_event_context(db,e);context["profile"]=profile;context["reason"]=reason;
        throw Error("unsupported_empty_controller",std::string(reason),std::move(context));
    };
    need(!e.ignored&&e.name==component_name,"profile requires a nonignored ControllerComponent");
    need(e.ordinal<db.chunks.size(),"Controller root ordinal outside chunk directory");
    const auto& root=db.chunks[e.ordinal];
    auto physical=[&](const Chunk& c,size_t ordinal) {
        need(c.ordinal==ordinal&&c.offset<=db.input.bytes.size()&&db.input.bytes.size()-c.offset>=8&&
            c.size<=db.input.bytes.size()-c.offset-8,"Controller chunk outside physical CDB range");
        need(c.tag.size()==4&&std::equal(c.tag.begin(),c.tag.end(),db.input.bytes.begin()+c.offset)&&
            db.integer(c.offset+4,4,c.payload())==c.size,"Controller chunk header does not match physical source");
    };
    physical(root,e.ordinal);
    need(root.tag=="OBJT"&&root.size==9&&uint16_t(e.key)==0,"profile requires OBJT, nine body bytes, slot zero");
    auto declared=[&](std::string_view name)->const Class& {
        auto it=db.classes.find(name);need(it!=db.classes.end(),"required Controller declaration missing");
        const auto& c=it->second;
        need(c.name==name&&db.strings.contains(c.ref)&&db.strings.at(c.ref)==name&&c.offset<root.offset&&
            c.version==0&&c.flags==0,"Controller declaration name/ref/timing/version/flags differ from v1");
        return c;
    };
    const auto& cls=declared(component_name);const auto& target=declared(target_name);
    need(cls.fields.size()==1&&target.fields.size()==2,"Controller declared field count differs from v1");
    auto field=[&](const Class& c,size_t i,std::string_view name,uint32_t type,uint16_t offset,uint16_t size) {
        const auto& f=c.fields[i];
        need(f.name==name&&f.type_ref==type&&f.native_offset==offset&&f.native_size==size,
            "Controller field name/type/order/native layout differs from v1");
    };
    field(cls,0,"upControllers",0xffffff05U,0,8);
    field(target,0,"MappingsA",0xffffff03U,0,24);field(target,1,"UseRandomOffset",0xffffff10U,24,1);
    need(e.ref==cls.ref&&db.integer(root.payload(),4,root.end())==cls.ref,"Controller root type does not match current declaration");
    need(db.integer(root.payload()+4,4,root.end())==target.ref,"Controller Ref must target dynamic Controllers declaration, not DB ID/enum/null");
    need(e.auxiliary.size()==1&&e.auxiliary[0]==e.ordinal+1&&e.ordinal+1<db.chunks.size(),
        "Controller requires exactly one immediately following LIST");
    const auto& list=db.chunks[e.ordinal+1];physical(list,e.ordinal+1);
    need(list.offset==root.end()&&list.tag=="LIST"&&list.size==8,"Controller LIST physical adjacency/tag/width differ from v1");
    // Do not accept a forged Event that silently omits trailing auxiliary chunks.
    // Actual Database::events ends aux at a root, declaration or index-control LIST.
    if(e.ordinal+2<db.chunks.size()) {
        const auto& next=db.chunks[e.ordinal+2];
        const bool control=std::any_of(db.lists.begin(),db.lists.end(),[&](const List& l){return l.ordinal==next.ordinal;});
        need(next.offset==list.end()&&(next.tag=="OBJT"||next.tag=="DIFF"||next.tag=="TYPE"||next.tag=="CLAS"||
            next.tag=="STRT"||next.tag=="BETH"||control),"extra Controller auxiliary or noncontiguous next boundary");
    } else need(list.end()==db.input.bytes.size(),"Controller last LIST must close physical EOF");
    EmptyControllerData data{target.ref,uint32_t(db.integer(list.payload(),4,list.end())),
        uint32_t(db.integer(list.payload()+4,4,list.end())),uint8_t(db.integer(root.payload()+8,1,root.end())),list.ordinal};
    need(data.list_element_type_ref==0xffffff01U&&data.mapping_count==0&&data.random_offset==0,
        "v1 requires intrinsic null element type, zero mapping count, raw bool 00");
    std::vector<Token> tokens{
        {root.payload(),4,root.ordinal,cls.ref,"root_class_ref","root","little_endian_integer",{}},
        {root.payload()+4,4,root.ordinal,target.ref,"ref_target_type","BSBind::ControllerComponent.upControllers","little_endian_integer",{}},
        {root.payload()+8,1,root.ordinal,data.random_offset,"scalar","BSBind::Controllers.UseRandomOffset","little_endian_integer",{}},
        {list.payload(),4,list.ordinal,data.list_element_type_ref,"list_element_type","BSBind::Controllers.MappingsA","little_endian_integer",{}},
        {list.payload()+4,4,list.ordinal,data.mapping_count,"list_count","BSBind::Controllers.MappingsA","little_endian_integer",{}}
    };
    // Rebuild each field, grouping by its actual physical chunk. Header bytes
    // are separate provenance; no whole-body copy masquerades as field proof.
    for(const auto* c:{&root,&list}) {
        size_t at=c->payload();
        for(const auto& t:tokens)if(t.ordinal==c->ordinal) {
            need(t.offset==at&&t.width<=c->end()-at,"Controller token gap/overlap");
            for(size_t i=0;i<t.width;++i)need(uint8_t(t.bits>>(8*i))==db.input.bytes[t.offset+i],"Controller field re-encoding differs from source");
            at+=t.width;
        }
        need(at==c->end(),"Controller per-chunk field proof does not close body");
    }
    need(!old||(old->name==component_name&&old->ref==e.ref&&old->children.empty()&&!old->opaque_directory&&
        ((old->kind=="qualified-empty-controller"&&old->empty_controller&&!old->controller_default_reset)||
         (old->kind=="reference-unapplied-controller-default"&&old->controller_default_reset&&!old->empty_controller))),
        "Controller OBJT cannot replace an incompatible prior value");
    auto n=std::make_shared<Value>();
    n->ref=e.ref;n->name=e.name;n->kind="qualified-empty-controller";n->state="local_observed";n->empty_controller=data;
    Origin origin{e.db,e.ordinal,root.payload(),e.name};std::vector<Copy> prior;
    if(old) {n->history=old->history;prior=old->inheritance;if(old->controller_default_reset)prior.push_back(*old->controller_default_reset);}
    n->history.push_back({origin,old?old->origin:std::optional<Origin>{},std::move(prior),false});n->origin=origin;
    return {e,std::move(n),std::move(tokens)};
}
Json empty_controller_event_json(const Database& db,const Decoded& d) {
    auto expected=decode_empty_controller_static(db,d.event,{});
    const auto& n=d.value;
    check(n&&n->kind=="qualified-empty-controller"&&n->state=="local_observed"&&n->empty_controller&&
        !n->controller_default_reset&&!n->opaque_directory&&n->children.empty()&&n->name==d.event.name&&n->ref==d.event.ref&&
        n->origin&&n->origin->db==d.event.db&&n->origin->ordinal==d.event.ordinal&&n->origin->offset==db.chunks[d.event.ordinal].payload()&&
        n->origin->path==d.event.name&&same_data(*n->empty_controller,*expected.value->empty_controller),
        "unsupported_empty_controller","Controller event descriptor/value contradicts source");
    check(d.tokens.size()==expected.tokens.size(),"unsupported_empty_controller","Controller event missing token proof");
    Json::Array tokens;
    for(size_t i=0;i<d.tokens.size();++i) {
        const auto& t=d.tokens[i];const auto& x=expected.tokens[i];
        check(t.offset==x.offset&&t.width==x.width&&t.ordinal==x.ordinal&&t.bits==x.bits&&t.label==x.label&&t.path==x.path&&
            t.encoding==x.encoding&&t.bytes==x.bytes,"unsupported_empty_controller","Controller event token proof contradicts source");
        tokens.push_back(Json::Object{{"offset",t.offset},{"width",t.width},{"chunk_ordinal",t.ordinal},{"value_bits",t.bits},
            {"label",t.label},{"path",t.path},{"encoding",t.encoding},{"raw_hex",db.hex(t.offset,t.width)}});
    }
    auto range=[&](size_t at,size_t bytes) {
        return Json::Object{{"offset",at},{"bytes",bytes},{"end_exclusive",at+bytes},{"raw_hex",db.hex(at,bytes)},
            {"sha256",sha256(std::span<const uint8_t>(db.input.bytes.data()+at,bytes))}};
    };
    Json::Array schemas,chunks;
    for(auto name:{component_name,target_name}) {
        const auto& c=db.classes.at(std::string(name));Json::Array fields;
        for(const auto& f:c.fields)fields.push_back(Json::Object{{"name",f.name},{"name_ref",f.name_ref},{"type_ref",f.type_ref},
            {"type_name",db.resolve(f.type_ref)},{"native_offset",f.native_offset},{"native_size",f.native_size},{"raw_offset",f.offset}});
        schemas.push_back(Json::Object{{"name",c.name},{"type_ref",c.ref},{"version",c.version},{"flags",c.flags},
            {"header_offset",c.offset},{"raw_declaration",range(c.offset,8+12+c.fields.size()*12)},{"fields",std::move(fields)}});
    }
    for(auto ordinal:{d.event.ordinal,n->empty_controller->list_ordinal}) {
        const auto& c=db.chunks[ordinal];chunks.push_back(Json::Object{{"ordinal",ordinal},{"tag",c.tag},
            {"header",range(c.offset,8)},{"payload",range(c.payload(),c.size)},{"field_roundtrip",true}});
    }
    auto j=payload_event_context(db,d.event);
    j["profile"]=profile;j["reference_source"]=reference;j["source_enum"]=source_enum(d.event.name);
    // Frozen reference vocabulary index (bsrefl.cpp at the pinned commit).
    // Do not widen the generic source_enum admission table for this codec.
    j["target_source_enum"]=131;j["schemas"]=std::move(schemas);j["chunks"]=std::move(chunks);
    j["tokens"]=std::move(tokens);j["typed_consumed_body_bytes"]=17;j["opaque_body_bytes"]=0;
    j["all_consumed_payloads_field_rebuilt"]=true;j["value"]=value_json(db,n);
    j["application_disposition"]="reference handler no-op; NOT engine semantics";j["animation_evaluated"]=false;
    return j;
}
Json controller_reset_json(const Database& db,const ControllerReset& r) {
    check(r.class_name==component_name&&r.slot==0&&db.has(r.copy.db)&&db.has(r.copy.from)&&
        db.objects[r.copy.db].base==r.copy.from&&db.has(r.copy.new_base)&&db.chain(r.copy.from).back()==r.copy.new_base&&
        r.source_value&&r.default_value&&r.source_value!=r.default_value&&
        r.source_value->name==r.class_name&&r.default_value->name==r.class_name&&r.source_value->ref==r.default_value->ref&&
        r.default_value->controller_default_reset&&same_copy(r.copy,*r.default_value->controller_default_reset),
        "unsupported_empty_controller","Controller reset identity/copy/default descriptor mismatch");
    const auto& s=r.source_value;
    check((s->kind=="qualified-empty-controller"&&s->origin&&s->origin->db==r.copy.from)||
        (s->kind=="reference-unapplied-controller-default"&&s->controller_default_reset&&s->controller_default_reset->db==r.copy.from),
        "unsupported_empty_controller","Controller reset source does not belong to copied base");
    return Json::Object{{"profile",profile},{"reference_source",reference},{"copy",copy_json(r.copy)},
        {"class_name",r.class_name},{"slot",r.slot},{"component_index",r.component_index},
        {"source_value",value_json(db,s)},{"default_value",value_json(db,r.default_value)},
        {"wire_payload_observed",false},{"allocator_zeroing_unknown",true},
        {"application_disposition","reference fresh allocation, handler unapplied; NOT engine constructor semantics"},{"animation_evaluated",false}};
}
Decoded decode_empty_controller_diff_static_v2(const Database& db,const Event& e,const Node& basis) {
    auto need=[&](bool ok,std::string_view reason) {
        if(ok)return;
        auto context=payload_event_context(db,e);context["profile"]="empty-controller-static-v2";context["reason"]=reason;
        throw Error("unsupported_empty_controller_diff",std::string(reason),std::move(context));
    };
    need(!e.ignored&&e.name==component_name&&uint16_t(e.key)==0&&db.has(e.db),"empty DIFF requires a nonignored ControllerComponent at valid owner/slot zero");
    need(e.ordinal<db.chunks.size(),"empty DIFF ordinal outside chunk directory");
    const auto& root=db.chunks[e.ordinal];
    auto physical=[&](const Chunk& c,size_t ordinal) {
        need(c.ordinal==ordinal&&c.offset<=db.input.bytes.size()&&db.input.bytes.size()-c.offset>=8&&
            c.size<=db.input.bytes.size()-c.offset-8,"empty DIFF boundary outside physical CDB");
        need(c.tag.size()==4&&std::equal(c.tag.begin(),c.tag.end(),db.input.bytes.begin()+c.offset)&&
            db.integer(c.offset+4,4,c.payload())==c.size,"empty DIFF boundary header contradicts source bytes");
    };
    physical(root,e.ordinal);
    need(root.tag=="DIFF"&&root.size==6,"only a six-byte Controller DIFF is qualified");
    const auto it=db.classes.find(component_name);need(it!=db.classes.end(),"empty DIFF Controller declaration missing");
    const auto& cls=it->second;
    need(cls.name==component_name&&db.strings.contains(cls.ref)&&db.strings.at(cls.ref)==component_name&&
        cls.offset<root.offset&&cls.version==0&&cls.flags==0&&cls.fields.size()==1,
        "empty DIFF Controller declaration name/ref/timing/version/flags/count differs");
    const auto& f=cls.fields[0];
    need(f.name=="upControllers"&&f.type_ref==0xffffff05U&&f.native_offset==0&&f.native_size==8,
        "empty DIFF Controller field name/type/native layout differs");
    need(e.ref==cls.ref&&db.integer(root.payload(),4,root.end())==cls.ref,"empty DIFF dynamic root ref differs from current Controller declaration");
    need(db.integer(root.payload()+4,2,root.end())==0xffffU,"only exact ffff is the qualified zero-field terminator");
    need(e.auxiliary.empty(),"empty DIFF cannot own auxiliaries");
    if(e.ordinal+1<db.chunks.size()) {
        const auto& next=db.chunks[e.ordinal+1];physical(next,e.ordinal+1);
        const bool control=std::any_of(db.lists.begin(),db.lists.end(),[&](const List& l){return l.ordinal==next.ordinal&&next.tag=="LIST";});
        const bool event=next.tag=="OBJT"||next.tag=="DIFF";
        need(next.offset==root.end()&&((event&&next.size>=4)||next.tag=="TYPE"||next.tag=="CLAS"||
            next.tag=="STRT"||next.tag=="BETH"||control),"empty DIFF has hidden physical aux or incomplete next boundary");
    } else need(root.end()==db.input.bytes.size(),"last empty DIFF must close physical EOF");
    need(basis&&basis->name==component_name&&basis->ref==cls.ref&&
        (basis->kind=="qualified-empty-controller"||basis->kind=="reference-unapplied-controller-default"),
        "empty DIFF needs a qualified source or fresh-default effective basis");
    // The existing specialized serializer checks descriptor/schema/Copy/source
    // consistency without changing the basis. Translate its failure to this
    // event's context; do not infer any new target Ref, List or Bool from DIFF6.
    try {(void)value_json(db,basis);} catch(const Error& cause) {
        auto context=payload_event_context(db,e);context["profile"]="empty-controller-static-v2";
        context["basis_error_code"]=cause.code();context["basis_error_message"]=cause.what();
        throw Error("unsupported_empty_controller_diff","empty DIFF effective basis is invalid",std::move(context));
    }
    if(basis->kind=="qualified-empty-controller") {
        need(basis->origin&&basis->origin->db==e.db&&basis->origin->ordinal<e.ordinal,
            "empty DIFF source basis must precede this event on the same owner");
    } else {
        const auto& copy=*basis->controller_default_reset;
        need(copy.db==e.db&&copy.ordinal&&*copy.ordinal<=e.ordinal,
            "empty DIFF default basis must come from a prior or current first-event copy, not future/EOF");
    }
    std::vector<Token> tokens{
        {root.payload(),4,root.ordinal,cls.ref,"root_class_ref","root","little_endian_integer",{}},
        {root.payload()+4,2,root.ordinal,0xffffU,"field_number",std::string(component_name),"little_endian_integer",{}}
    };
    size_t at=root.payload();
    for(const auto& token:tokens) {
        need(token.offset==at&&token.width<=root.end()-at,"empty DIFF token gap/overlap");
        for(size_t i=0;i<token.width;++i)need(uint8_t(token.bits>>(8*i))==db.input.bytes[token.offset+i],"empty DIFF field re-encoding differs");
        at+=token.width;
    }
    need(at==root.end(),"empty DIFF tokens do not close the six-byte body");
    // Semantic snapshot only, not a claim about native allocation/refcount/COW.
    // In particular, do not append this event to the basis origin/history.
    return {e,basis,std::move(tokens)};
}
Json empty_controller_diff_event_json_v2(const Database& db,const Decoded& d) {
    const auto expected=decode_empty_controller_diff_static_v2(db,d.event,d.value);
    check(d.tokens.size()==expected.tokens.size(),"unsupported_empty_controller_diff","empty DIFF token proof missing");
    Json::Array tokens;
    for(size_t i=0;i<d.tokens.size();++i) {
        const auto& t=d.tokens[i];const auto& x=expected.tokens[i];
        check(t.offset==x.offset&&t.width==x.width&&t.ordinal==x.ordinal&&t.bits==x.bits&&t.label==x.label&&
            t.path==x.path&&t.encoding==x.encoding&&t.bytes==x.bytes,"unsupported_empty_controller_diff","empty DIFF token proof contradicts source");
        tokens.push_back(Json::Object{{"offset",t.offset},{"width",t.width},{"chunk_ordinal",t.ordinal},
            {"value_bits",t.bits},{"label",t.label},{"path",t.path},{"encoding",t.encoding},{"raw_hex",db.hex(t.offset,t.width)}});
    }
    const auto& root=db.chunks[d.event.ordinal];const auto& cls=db.classes.at(std::string(component_name));const auto& f=cls.fields[0];
    auto range=[&](size_t at,size_t bytes) {
        return Json::Object{{"offset",at},{"bytes",bytes},{"end_exclusive",at+bytes},{"raw_hex",db.hex(at,bytes)},
            {"sha256",sha256(std::span<const uint8_t>(db.input.bytes.data()+at,bytes))}};
    };
    auto j=payload_event_context(db,d.event);j["profile"]="empty-controller-static-v2";j["reference_source"]=reference;
    j["source_enum"]=source_enum(component_name);j["operation"]="empty-diff-no-field-writes";j["field_write_count"]=0;
    j["tokens"]=std::move(tokens);j["typed_consumed_body_bytes"]=6;j["opaque_body_bytes"]=0;
    j["all_consumed_payloads_field_rebuilt"]=true;
    j["chunks"]=Json::Array{Json::Object{{"ordinal",root.ordinal},{"tag",root.tag},{"header",range(root.offset,8)},
        {"payload",range(root.payload(),root.size)},{"field_roundtrip",true}}};
    j["component_schema"]=Json::Object{{"name",cls.name},{"type_ref",cls.ref},{"version",cls.version},{"flags",cls.flags},
        {"header_offset",cls.offset},{"raw_declaration",range(cls.offset,24+8)},
        {"fields",Json::Array{Json::Object{{"name",f.name},{"name_ref",f.name_ref},{"type_ref",f.type_ref},
            {"native_offset",f.native_offset},{"native_size",f.native_size},{"raw_offset",f.offset}}}}};
    j["effective_basis"]=value_json(db,d.value);j["effective_basis_state"]=d.value->state;
    j["basis_unchanged"]=true;j["snapshot_semantics"]="unchanged product effective-basis Node; native COW unobserved";
    j["application_disposition"]="reference handler no-op; NOT engine semantics";j["animation_evaluated"]=false;
    return j;
}
}
