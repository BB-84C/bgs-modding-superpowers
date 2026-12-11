#include "internal.hpp"
#include <bit>
#include <cmath>
#include <algorithm>

namespace bgs::scene::sfmat {
Node clone(const Node& old) {
    if(!old) return {}; auto n=std::make_shared<Value>(*old);
    for(auto& child:n->children) child=clone(child); return n;
}
size_t retained_units(const Node& n,size_t depth) {
    if(!n)return 0;
    check(depth<=max_depth,"cdb_budget","retained value depth");
    size_t units=1+n->history.size()+n->inheritance.size()+(n->bytes.size()+n->c_string.size())/16;
    // Specialized fixed-size descriptors are retained state too, not wire tokens.
    units+=size_t(n->empty_controller.has_value())+size_t(n->controller_default_reset.has_value());
    for(const auto& h:n->history) units+=h.prior_inheritance.size();
    for(const auto& c:n->children) {units+=retained_units(c,depth+1);check(units<=1000000,"cdb_budget","retained typed provenance budget");}
    check(units<=1000000,"cdb_budget","retained typed provenance budget");return units;
}
namespace {
std::string byte_text(std::string_view raw) {
    // Lossless byte->Unicode U+0000..U+00FF view. Raw bytes are separate;
    // deliberately NOT a claim that an authored byte string was UTF-8.
    std::string out;
    for(unsigned char c:raw) {if(c<128) out+=char(c);else {out+=char(0xc0|(c>>6));out+=char(0x80|(c&63));}} return out;
}
struct Decoder {
    const Database& db; const Event& e; size_t pos,end,nodes=0; std::vector<Token> tokens;
    uint64_t take(size_t width,std::string label,const std::string& path) {
        check(tokens.size()<100000,"cdb_budget","typed tokens"); auto at=pos; auto n=db.integer(pos,width,end); pos+=width;
        tokens.push_back({at,width,e.ordinal,n,std::move(label),path,"little_endian_integer",{}}); return n;
    }
    Node load(uint32_t ref,const Node& old,const std::string& path,size_t depth) {
        check(depth<=max_depth&&++nodes<=20000,"cdb_budget","typed value depth/node budget");
        auto name=db.resolve(ref); bool intrinsic=ref>=0xffffff01U&&ref<=0xffffff13U;
        unsigned typ=intrinsic?ref-0xffffff01U:99;
        Node n=old&&old->name==name?clone(old):std::make_shared<Value>();
        n->ref=ref; n->name=name;
        auto previous=n->origin; Origin origin{e.db,e.ordinal,pos,path};
        bool diff=db.chunks[e.ordinal].tag=="DIFF";
        n->origin=origin; n->state="local_observed";
        n->history.push_back({origin,previous,{},diff});
        if(intrinsic||name=="BSComponentDB2::ID") { n->history.back().prior_inheritance=n->inheritance; n->inheritance.clear(); }
        auto fields=[&](size_t count,auto&& fn) {
            if(!diff) {for(size_t i=0;i<count;++i) fn(i);return;}
            while(pos<end) {
                check(end-pos>=2,"malformed_cdb","partial DIFF field marker"); auto marker=uint16_t(take(2,"field_number",path));
                if(marker&0x8000) return;
                check(marker<count,"malformed_cdb","DIFF field number exceeds class fields"); fn(marker);
            }
        };
        if(!intrinsic) {
            if(source_enum(name)<=18) {auto context=payload_event_context(db,e);context["nested_class_name"]=name;context["nested_type_ref"]=ref;context["offset"]=pos;context["path"]=path;throw Error("unsupported_source_vocabulary","selected nested class is outside pinned material vocabulary",std::move(context));}
            auto it=db.classes.find(name); check(it!=db.classes.end(),"unsupported_selected_type","class missing declaration"); const auto& cls=it->second;
            check(cls.offset<db.chunks[e.ordinal].offset,"unsupported_selected_type","selected class was not declared at event time");
            check(!(cls.flags&4)&&name!="BSBind::ControllerComponent"&&name!=directory_type&&name!=directory_component,"unsupported_selected_type","selected USER/controller semantics are not implemented");
            if(name=="BSComponentDB2::ID") {
                check(cls.fields.size()==1&&cls.fields[0].type_ref==0xffffff0dU,"unsupported_selected_type","ID schema must contain uint32");
                n->kind="db_id"; n->bits=0;n->width=4;n->scalar=uint64_t(0);n->state="raw-zero-reset";n->children.clear();
                fields(1,[&](size_t){n->bits=take(4,"db_id",path); n->scalar=n->bits;n->state="local_observed";}); return n;
            }
            n->kind="class"; if(n->children.size()!=cls.fields.size()) n->children.resize(cls.fields.size());
            fields(cls.fields.size(),[&](size_t i){ const auto& f=cls.fields[i]; n->children[i]=load(f.type_ref,n->children[i],path+"."+f.name,depth+1); }); return n;
        }
        n->nonfinite.clear();
        if(typ==1) {
            auto length=size_t(take(2,"string_length",path)); check(length<=end-pos,"malformed_cdb","String byte length outside chunk");
            check(tokens.size()<100000,"cdb_budget","String token");
            n->kind="string"; n->bytes.assign(db.input.bytes.begin()+pos,db.input.bytes.begin()+pos+length);
            n->trailing_nul=!n->bytes.empty()&&n->bytes.back()==0;
            auto display=n->bytes; if(n->trailing_nul) display.pop_back(); n->scalar=byte_text(display);
            n->c_string=n->bytes.substr(0,n->bytes.find('\0'));
            tokens.push_back({pos,length,e.ordinal,0,"string_bytes",path,"byte_string",n->bytes});pos+=length;return n;
        }
        if(typ==4) {
            auto target=uint32_t(take(4,"ref_target_type",path));n->kind="ref";
            if(n->children.size()!=1) n->children.resize(1);
            n->children[0]=load(target,n->children[0],path+".<ref>",depth+1);return n;
        }
        check(typ>=7&&typ<=17,"unsupported_selected_type","selected null/list/map/unknown intrinsic is not implemented");
        constexpr size_t widths[]{1,1,2,2,4,4,8,8,1,4,8};
        n->width=widths[typ-7];n->bits=take(n->width,"scalar",path);n->kind="scalar";
        if(typ==15) n->scalar=bool(n->bits);
        else if(typ==16||typ==17) {
            double x=typ==16?double(std::bit_cast<float>(uint32_t(n->bits))):std::bit_cast<double>(n->bits);
            tokens.back().encoding="float_bits";
            if(std::isfinite(x)) n->scalar=x;
            else {n->nonfinite=std::isnan(x)?"nan":(std::signbit(x)?"negative_infinity":"positive_infinity"); n->scalar=n->nonfinite;}
        } else if(typ==7||typ==9||typ==11||typ==13) {
            auto v=n->bits;
            if(n->width<8 && (v&(uint64_t(1)<<(n->width*8-1)))) v|=(~uint64_t(0))<<(n->width*8);
            n->scalar=std::bit_cast<int64_t>(v);
        } else n->scalar=n->bits;
        return n;
    }
};
void inherited(const Node& n,const Copy& c) {
    if(!n) return; n->inheritance.push_back(c);for(const auto& child:n->children) inherited(child,c);
}
}
Decoded decode(const Database& db,const Event& e,const Node& old) {
    check(!e.ignored,"unsupported_selected_type","source-ignored event must not enter decoder");
    const auto& c=db.chunks[e.ordinal]; Decoder decoder{db,e,c.payload(),c.end(),0,{}};
    auto ref=uint32_t(decoder.take(4,"root_class_ref","root")); check(ref==e.ref,"malformed_cdb","event type mismatch");
    Node value=decoder.load(ref,old,e.name,0);
    check(decoder.pos==decoder.end,"unsupported_selected_payload","selected payload has unconsumed bytes");
    check(e.auxiliary.empty(),"unsupported_selected_payload","selected auxiliary semantics are not implemented");
    size_t expected=c.payload();
    for(const auto& t:decoder.tokens) {
        check(t.offset==expected,"field_roundtrip","noncontiguous typed tokens");
        // Re-encode each parsed scalar/marker/string, not a whole payload copy.
        std::vector<uint8_t> encoded;
        if(t.encoding=="byte_string") encoded.assign(t.bytes.begin(),t.bytes.end());
        else for(size_t i=0;i<t.width;++i) encoded.push_back(uint8_t(t.bits>>(8*i)));
        check(encoded.size()==t.width&&std::equal(encoded.begin(),encoded.end(),db.input.bytes.begin()+t.offset),"field_roundtrip","typed re-encoding differs from source");expected+=t.width;
    }
    check(expected==c.end(),"field_roundtrip","typed field re-encoding does not close payload");
    return {e,std::move(value),std::move(decoder.tokens)};
}
Replay replay(const Database& db,const std::set<uint32_t>& selected,const std::vector<Event>& events,const PayloadPolicy& consume_payload,ReplayProfile profile) {
    Replay r;size_t token_budget=0,retained_budget=0,directory_bytes=0;
    for(auto id:selected) r.states.emplace(id,State{db.objects[id].base,db.objects[id].base,{}});
    std::set<uint32_t> stack;
    auto copy_base=[&](auto&& self,uint32_t id,std::optional<size_t> ordinal)->void {
        check(stack.insert(id).second,"base_cycle","cyclic native base copy"); check(stack.size()<=max_depth,"cdb_budget","native base copy depth");
        auto& o=r.states.at(id); auto from=o.native_base; check(r.states.contains(from),"bad_reference","base outside selected closure");
        auto& parent=r.states.at(from);
        if(parent.native_base&&r.states.at(parent.native_base).native_base) self(self,from,ordinal);
        Copy rec{id,from,parent.native_base,ordinal}; o.native_base=parent.native_base;o.components=parent.components;
        for(size_t index=0;index<o.components.size();++index) {
            auto& c=o.components[index];
            if(c.name=="BSBind::ControllerComponent"&&!c.payload_skipped) {
                check(profile==ReplayProfile::empty_controller_static_v1||profile==ReplayProfile::empty_controller_static_v2,
                    "unsupported_selected_type","controller inheritance requires explicit reset semantics");
                check(c.slot==0&&c.value&&(c.value->kind=="qualified-empty-controller"||c.value->kind=="reference-unapplied-controller-default"),
                    "unsupported_empty_controller","Controller copy requires qualified source or valid reference default marker");
                // Validate the specialized descriptor, not a generic scalar or
                // class clone. The parent value remains an immutable snapshot.
                (void)value_json(db,c.value);
                auto source=c.value;auto fresh=std::make_shared<Value>();
                fresh->ref=source->ref;fresh->name=c.name;fresh->kind="reference-unapplied-controller-default";
                fresh->state="reference-unapplied-controller-default";fresh->controller_default_reset=rec;
                r.controller_resets.push_back({rec,c.name,c.slot,index,source,fresh});c.value=std::move(fresh);
                retained_budget+=1+retained_units(source)+retained_units(c.value);
            } else {
                c.value=clone(c.value);inherited(c.value,rec);
            }
            check(retained_budget<=1000000,"cdb_budget","aggregate selected token/provenance budget");
        }
        r.copies.push_back(rec);stack.erase(id);
    };
    for(const auto& e:events) {
        if(e.ignored) {r.dispositions[e.ordinal]=PayloadDisposition::source_ignored;continue;}
        auto& o=r.states.at(e.db);auto base=o.native_base;
        if(base&&r.states.at(base).native_base) copy_base(copy_base,e.db,e.ordinal);
        auto it=std::find_if(o.components.begin(),o.components.end(),[&](const Component& c){return c.name==e.name&&c.slot==uint16_t(e.key);});
        if(it==o.components.end()) {o.components.push_back({e.name,uint16_t(e.key),{}, {}});it=std::prev(o.components.end());}
        // Every valid root has already triggered copyBaseObject and allocated
        // its component at the original source ordinal. Non-RGB/unused USER
        // payloads may remain opaque, but cannot delay that structural event.
        if(profile==ReplayProfile::export_color_fallback&&
            (e.name==directory_component||e.name=="BSBind::ControllerComponent"||(consume_payload&&!consume_payload(e)))) {
            it->value.reset();it->payload_skipped=true;it->ordinals.push_back(e.ordinal);
            r.skipped_payload_events.push_back(e);r.dispositions[e.ordinal]=PayloadDisposition::consumer_skipped;continue;
        }
        if((profile==ReplayProfile::empty_controller_static_v1||profile==ReplayProfile::empty_controller_static_v2)&&e.name=="BSBind::ControllerComponent") {
            check(!it->payload_skipped,"unsupported_empty_controller","cannot qualify Controller after a prior consumer skip");
            const bool empty_diff=profile==ReplayProfile::empty_controller_static_v2&&e.ordinal<db.chunks.size()&&db.chunks[e.ordinal].tag=="DIFF";
            auto d=empty_diff?decode_empty_controller_diff_static_v2(db,e,it->value):decode_empty_controller_static(db,e,it->value);
            token_budget+=d.tokens.size();retained_budget+=retained_units(d.value);
            check(token_budget<=200000&&retained_budget<=1000000,"cdb_budget","aggregate selected token/provenance budget");
            it->value=d.value;it->ordinals.push_back(e.ordinal);r.events.push_back(std::move(d));r.dispositions[e.ordinal]=PayloadDisposition::typed;continue;
        }
        if(e.name==directory_component) {
            check(!it->payload_skipped,"unsupported_directory_metadata","Directory metadata cannot follow an ordinary consumer skip");
            auto value=qualify_directory_metadata(db,e,it->value,directory_bytes);
            retained_budget+=retained_units(value);check(retained_budget<=1000000,"cdb_budget","aggregate selected token/provenance budget");
            it->value=value;it->ordinals.push_back(e.ordinal);
            r.directory_events.push_back({e,std::move(value)});r.dispositions[e.ordinal]=PayloadDisposition::directory_opaque;continue;
        }
        if(consume_payload&&!consume_payload(e)) {
            it->value.reset();it->payload_skipped=true;it->ordinals.push_back(e.ordinal);
            r.skipped_payload_events.push_back(e);r.dispositions[e.ordinal]=PayloadDisposition::consumer_skipped;continue;
        }
        // Policies are expected to be stable per (object,class,slot) during a
        // replay. Never decode a DIFF against a knowingly incomplete prior value.
        check(!it->payload_skipped,"unsupported_selected_payload","cannot consume a component after skipping an earlier payload in this replay");
        auto d=decode(db,e,it->value);
        token_budget+=d.tokens.size();retained_budget+=retained_units(d.value);
        check(token_budget<=200000&&retained_budget<=1000000,"cdb_budget","aggregate selected token/provenance budget");
        it->value=d.value;it->ordinals.push_back(e.ordinal);r.events.push_back(std::move(d));r.dispositions[e.ordinal]=PayloadDisposition::typed;
    }
    for(auto& [id,o]:r.states) if(o.native_base&&r.states.at(o.native_base).native_base) copy_base(copy_base,id,{});
    return r;
}
Json origin_json(const std::optional<Origin>& origin) {
    if(!origin) return {};const auto& o=*origin;
    return Json::Object{{"db_id",o.db},{"root_ordinal",o.ordinal},{"chunk_ordinal",o.ordinal},{"offset",o.offset},{"path",o.path}};
}
Json copy_json(const Copy& c) {return Json::Object{{"action","copyBaseObject"},{"db_id",c.db},{"from_db_id",c.from},{"new_native_base",c.new_base},{"root_ordinal",c.ordinal?Json(*c.ordinal):Json()}};}
Json value_json(const Database& db,const Node& n,size_t depth) {
    check(depth<=max_depth,"cdb_budget","output typed depth");
    if(!n) return {};
    const bool controller=n->kind=="qualified-empty-controller",reset=n->kind=="reference-unapplied-controller-default";
    check((!n->empty_controller||controller)&&(!n->controller_default_reset||reset)&&
        (n->name!="BSBind::ControllerComponent"||controller||reset),"unsupported_empty_controller","Controller descriptor/kind mismatch");
    Json::Array lineage,history,fields;for(const auto& c:n->inheritance) lineage.push_back(copy_json(c));
    for(const auto& h:n->history) {Json::Array prior;for(const auto& c:h.prior_inheritance) prior.push_back(copy_json(c));history.push_back(Json::Object{{"action",h.diff?"load_diff":"load_objt"},{"origin",origin_json(h.origin)},{"previous_origin",origin_json(h.previous)},{"prior_inheritance",std::move(prior)}});}
    Json j=Json::Object{{"type_ref",n->ref},{"type_name",n->name},{"kind",n->kind},{"state",n->state},{"origin",origin_json(n->origin)},{"inheritance",std::move(lineage)},{"history",std::move(history)}};
    if(controller) {
        check(n->empty_controller&&!n->controller_default_reset&&!n->opaque_directory&&n->children.empty()&&n->origin&&
            n->name=="BSBind::ControllerComponent"&&n->state=="local_observed"&&n->inheritance.empty(),
            "unsupported_empty_controller","qualified Controller missing or incompatible descriptor/origin");
        const auto& x=*n->empty_controller;
        Event e;e.ordinal=n->origin->ordinal;e.db=n->origin->db;e.ref=n->ref;e.name=n->name;e.auxiliary={x.list_ordinal};
        auto expected=decode_empty_controller_static(db,e,{});const auto& observed=*expected.value->empty_controller;
        check(x.target_type_ref==observed.target_type_ref&&x.list_element_type_ref==observed.list_element_type_ref&&
            x.mapping_count==observed.mapping_count&&x.random_offset==observed.random_offset&&x.list_ordinal==observed.list_ordinal&&
            n->origin->offset==expected.value->origin->offset&&n->origin->path==n->name&&!n->history.empty()&&
            n->history.back().origin.db==n->origin->db&&n->history.back().origin.ordinal==n->origin->ordinal&&
            n->history.back().origin.offset==n->origin->offset&&n->history.back().origin.path==n->origin->path&&!n->history.back().diff,
            "unsupported_empty_controller","qualified Controller descriptor/history contradicts source");
        j["profile"]="empty-controller-static-v1";j["declared_field_count"]=1;
        j["observed_controller"]=Json::Object{{"target_type_ref",x.target_type_ref},{"target_type_name","BSBind::Controllers"},
            {"list_element_type_ref",x.list_element_type_ref},{"list_element_type_name","null"},{"mapping_count",x.mapping_count},
            {"random_offset",x.random_offset},{"use_random_offset",false},{"list_ordinal",x.list_ordinal},
            {"mapping_instances_decoded",0},{"address_instances_decoded",0}};
        return j;
    }
    if(reset) {
        auto cls=db.classes.find("BSBind::ControllerComponent");
        check(n->controller_default_reset&&!n->empty_controller&&!n->opaque_directory&&n->children.empty()&&!n->origin&&
            n->history.empty()&&n->inheritance.empty()&&n->name=="BSBind::ControllerComponent"&&n->state==n->kind&&
            cls!=db.classes.end()&&n->ref==cls->second.ref&&cls->second.version==0&&cls->second.flags==0&&cls->second.fields.size()==1&&
            cls->second.fields[0].name=="upControllers"&&cls->second.fields[0].type_ref==0xffffff05U&&
            cls->second.fields[0].native_offset==0&&cls->second.fields[0].native_size==8,
            "unsupported_empty_controller","reference Controller default missing or incompatible descriptor");
        const auto& c=*n->controller_default_reset;
        check(db.has(c.db)&&db.has(c.from)&&db.has(c.new_base)&&db.objects[c.db].base==c.from&&db.chain(c.from).back()==c.new_base&&
            (!c.ordinal||(c.ordinal.value()<db.chunks.size()&&cls->second.offset<db.chunks[*c.ordinal].offset&&
                (db.chunks[*c.ordinal].tag=="OBJT"||db.chunks[*c.ordinal].tag=="DIFF"))),
            "unsupported_empty_controller","reference Controller default copy provenance invalid");
        j["profile"]="empty-controller-static-v1";j["class_name"]=n->name;j["declared_field_count"]=1;
        j["copy"]=copy_json(c);j["wire_payload_observed"]=false;j["allocator_zeroing_unknown"]=true;
        j["application_disposition"]="reference fresh allocation, handler unapplied; NOT engine constructor semantics";
        return j;
    }
    if(n->kind=="opaque-directory") {check(bool(n->opaque_directory),"unsupported_directory_metadata","opaque Directory marker missing raw provenance");j["opaque_metadata"]=*n->opaque_directory;return j;}
    if(n->kind=="class") {
        const auto& def=db.classes.at(n->name);
        for(size_t i=0;i<n->children.size();++i) fields.push_back(Json::Object{{"index",i},{"name",def.fields[i].name},{"declared_type_ref",def.fields[i].type_ref},{"value",value_json(db,n->children[i],depth+1)},{"missing_state",n->children[i]?Json():Json("raw-zero-null-child; NOT CE2 constructor default")}});
        j["class_name"]=n->name;j["fields"]=std::move(fields);
    } else if(n->kind=="ref") j["child"]=value_json(db,n->children.at(0),depth+1);
    else {
        j["value"]=std::visit([](const auto& v)->Json{return Json(v);},n->scalar);
        if(n->kind=="string") {
            constexpr char digits[]="0123456789abcdef";std::string raw;for(unsigned char c:n->bytes){raw+=digits[c>>4];raw+=digits[c&15];}
            j["value_bytes_hex"]=raw;j["counted_trailing_nul"]=n->trailing_nul;j["source_c_string"]=byte_text(n->c_string);j["text_policy"]="lossless Latin-1 byte view encoded as UTF-8; raw bytes authoritative";
        } else { j["value_bits"]=n->bits;j["wire_width"]=n->width;if(!n->nonfinite.empty()) j["nonfinite_state"]=n->nonfinite; }
    } return j;
}
}
