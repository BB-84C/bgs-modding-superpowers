#include "internal.hpp"
#include <algorithm>
#include <span>

namespace bgs::scene::sfmat {
namespace {
constexpr std::string_view profile="directory-objt-user23-mapc-v1";
Json source_json(const Database& db) {
    const auto& s=db.input.source;
    return Json::Object{{"logical_path",s.logical_path},{"physical_path",path_to_utf8(s.physical_path)},{"size",s.size},{"sha256",s.sha256}};
}
}
Json payload_event_context(const Database& db,const Event& e) {
    Json j=Json::Object{{"source",source_json(db)},{"db_id",e.db},{"root_ordinal",e.ordinal},{"class_name",e.name},{"type_ref",e.ref},{"wire_key",e.key},{"slot",uint16_t(e.key)},{"component_info_index",e.component_index},{"component_info_row_offset",e.row_offset},{"epoch",e.epoch}};
    if(e.ordinal<db.chunks.size()) {
        const auto& c=db.chunks[e.ordinal];
        j["tag"]=c.tag;j["header_offset"]=c.offset;j["payload_start"]=c.payload();j["payload_bytes"]=c.size;
    }
    return j;
}
Node qualify_directory_metadata(const Database& db,const Event& e,const Node& old,size_t& retained_bytes) {
    // Pinned NifSkope 380631a408c54f82bfbd70786c75e8bfa4945ecb:
    // bsrefl.cpp enum 133/134; matcomps.cpp readDirectoryComponent ignores p.
    // This is reference-viewer application behavior, NOT engine semantics.
    // Only the observed envelope is qualified; USER/Map bodies are not decoded.
    auto need=[&](bool ok,std::string_view reason,const Chunk* at=nullptr) {
        if(ok)return;
        auto context=payload_event_context(db,e);context["profile"]=profile;context["reason"]=reason;
        if(at)context["failed_range"]=Json::Object{{"ordinal",at->ordinal},{"tag",at->tag},{"header_offset",at->offset},{"payload_bytes",at->size}};
        throw Error("unsupported_directory_metadata",std::string(reason),std::move(context));
    };
    need(e.name==directory_component&&!e.ignored,"only a nonignored DirectoryComponent root may enter this profile");
    need(e.ordinal<db.chunks.size(),"root ordinal outside chunk directory");
    const auto& root=db.chunks[e.ordinal];
    auto physical=[&](const Chunk& c) {
        need(c.ordinal<db.chunks.size()&&c.offset<=db.input.bytes.size()&&db.input.bytes.size()-c.offset>=8&&c.size<=db.input.bytes.size()-c.offset-8,"chunk physical range outside CDB",&c);
    };
    physical(root);
    need(root.tag=="OBJT"&&root.size==8&&uint16_t(e.key)==0,"profile requires OBJT, slot zero, eight payload bytes",&root);
    auto declared=[&](std::string_view name,uint32_t version,uint16_t flags)->const Class& {
        auto it=db.classes.find(name);need(it!=db.classes.end(),"required directory class declaration missing");
        const auto& cls=it->second;
        need(cls.offset<root.offset&&cls.version==version&&cls.flags==flags,"directory class declaration order/version/flags differ from profile");
        return cls;
    };
    const auto& cls=declared(directory_component,2,0);
    const auto& directory=declared(directory_type,0,4);
    auto field=[&](const Class& c,size_t index,std::string_view name,uint32_t type) {
        need(index<c.fields.size()&&c.fields[index].name==name&&c.fields[index].type_ref==type,"directory field name/type/order differs from profile");
    };
    need(cls.fields.size()==1&&directory.fields.size()==3,"directory class field count differs from profile");
    field(cls,0,"upDir",0xffffff05U);
    field(directory,0,"Name",0xffffff02U);field(directory,1,"Children",0xffffff04U);field(directory,2,"SourceDirectoryHash",0xffffff0fU);
    need(e.ref==cls.ref&&db.integer(root.payload(),4,root.end())==cls.ref,"root type must match declared DirectoryComponent",&root);
    need(db.integer(root.payload()+4,4,root.end())==directory.ref,"root ref target must be declared Directory type, not null or DB object ID",&root);
    need(e.auxiliary.size()==2,"directory requires exactly USER then MAPC auxiliaries");
    need(e.auxiliary[0]==e.ordinal+1&&e.auxiliary[1]==e.ordinal+2&&e.ordinal+2<db.chunks.size(),"directory auxiliaries must be contiguous chunk ordinals");
    const auto& user=db.chunks[e.auxiliary[0]];const auto& map=db.chunks[e.auxiliary[1]];
    physical(user);physical(map);
    need(user.offset==root.end()&&map.offset==user.end(),"directory auxiliaries must be contiguous physical ranges");
    need(user.tag=="USER"&&user.size==23,"directory requires observed USER23 envelope",&user);
    need(db.integer(user.payload(),4,user.end())==directory.ref&&db.integer(user.payload()+4,4,user.end())==directory.ref,"USER type headers must both be dynamic Directory refs",&user);
    need(map.tag=="MAPC"&&map.size>=12,"directory requires MAPC with complete twelve-byte header",&map);
    need(db.integer(map.payload(),4,map.end())==0xffffff02U&&db.integer(map.payload()+4,4,map.end())==0xffffff05U,"MAPC headers must be String/<ref>",&map);
    const uint64_t count=db.integer(map.payload()+8,4,map.end());
    const uint64_t upper=std::min(uint64_t(32767),(uint64_t(map.size)-12)/6);
    need(count>=1&&count<=upper,"MAPC count violates bounded envelope necessary condition",&map);
    // count is never used for allocation, traversal, entry decode or output
    // leaf/token counts. Body validity and field roundtrip remain unclaimed.
    const size_t charge=root.size+8+user.size+8+map.size+8;
    need(charge<=max_directory_event_bytes,"opaque directory event exceeds 64 KiB consumer budget");
    need(retained_bytes<=max_directory_replay_bytes&&charge<=max_directory_replay_bytes-retained_bytes,"opaque directory replay exceeds 4 MiB consumer budget");
    retained_bytes+=charge;
    auto range=[&](size_t offset,size_t size) {
        need(offset<=db.input.bytes.size()&&size<=db.input.bytes.size()-offset,"retained provenance range outside CDB");
        return Json::Object{{"offset",offset},{"bytes",size},{"end_exclusive",offset+size},{"raw_hex",db.hex(offset,size)},{"sha256",sha256(std::span<const uint8_t>(db.input.bytes.data()+offset,size))}};
    };
    auto chunk_json=[&](const Chunk& c) {
        return Json::Object{{"ordinal",c.ordinal},{"tag",c.tag},{"header_offset",c.offset},{"header",range(c.offset,8)},{"payload",range(c.payload(),c.size)},{"payload_state","opaque; envelope qualified only"}};
    };
    auto schema=[&](const Class& c) {
        Json::Array fields;
        for(const auto& f:c.fields)fields.push_back(Json::Object{{"name",f.name},{"name_ref",f.name_ref},{"type_ref",f.type_ref},{"type",db.resolve(f.type_ref)},{"data_offset",f.native_offset},{"data_size",f.native_size},{"raw_offset",f.offset},{"wire_offset_inference",false}});
        return Json::Object{{"name",c.name},{"class_ref",c.ref},{"version",c.version},{"flags",c.flags},{"header_offset",c.offset},{"raw_declaration",range(c.offset,8+12+c.fields.size()*12)},{"fields",std::move(fields)}};
    };
    auto descriptor=Json::Object{{"profile",profile},{"payload_state","qualified-directory-opaque"},{"source",source_json(db)},{"event",payload_event_context(db,e)},{"root",chunk_json(root)},{"auxiliaries",Json::Array{chunk_json(user),chunk_json(map)}},{"schemas",Json::Array{schema(cls),schema(directory)}},{"component_row",range(e.row_offset,8)},{"opaque_payloads_decoded",false},{"map_entries_decoded",false},{"field_roundtrip_claimed",false},{"map_count",count},{"map_envelope_upper_bound",upper},{"retained_raw_bytes",charge},{"application_disposition","reference handler no-op; NOT engine semantics"},{"reference_source","NifSkope 380631a408c54f82bfbd70786c75e8bfa4945ecb readDirectoryComponent"}};
    need(!old||old->kind=="opaque-directory","cannot replace typed/consumer-skipped directory state");
    Node n=old?clone(old):std::make_shared<Value>();
    Origin origin{e.db,e.ordinal,root.payload(),e.name};auto previous=n->origin;
    n->history.push_back({origin,previous,n->inheritance,false});n->inheritance.clear();
    n->ref=e.ref;n->name=e.name;n->kind="opaque-directory";n->state="qualified-directory-opaque";n->origin=origin;n->children.clear();
    n->opaque_directory=std::make_shared<const Json>(std::move(descriptor));return n;
}
Json directory_event_json(const Database& db,const DirectoryEvent& d) {
    auto row=payload_event_context(db,d.event);row["payload_state"]="qualified-directory-opaque";
    row["application_disposition"]="reference handler no-op; NOT engine semantics";
    row["value"]=value_json(db,d.value);row["all_consumed_payloads_field_rebuilt"]=false;return row;
}
}
