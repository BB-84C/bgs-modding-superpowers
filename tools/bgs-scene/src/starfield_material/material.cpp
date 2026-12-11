#include "internal.hpp"
#include <algorithm>

namespace bgs::scene {
namespace sfmat {
void Database::index_material_identities() {
    if(material_identities)return;
    // A uint32_t per occupied .mat row, at most one per admitted Object slot.
    // Retain duplicates; ambiguity is raised only for a queried full identity.
    std::vector<uint32_t> ids;
    const auto mat=resource_id("materials/probe.mat")[1];
    for(uint32_t i=1;i<objects.size();++i)if(has(i)&&objects[i].identity[1]==mat)ids.push_back(i);
    std::sort(ids.begin(),ids.end(),[&](uint32_t a,uint32_t b){return objects[a].identity<objects[b].identity;});
    material_identities.emplace(std::move(ids));
}
uint32_t Database::material_identity_target(const Identity& identity) const {
    constexpr auto duplicate="full resource identity has multiple current objects";
    uint32_t target=0;
    if(material_identities) {
        const auto& ids=*material_identities;
        const auto it=std::lower_bound(ids.begin(),ids.end(),identity,
            [&](uint32_t id,const Identity& key){return objects[id].identity<key;});
        if(it!=ids.end()&&objects[*it].identity==identity) {
            target=*it;
            check(it+1==ids.end()||objects[*(it+1)].identity!=identity,"ambiguous_material",duplicate);
        }
    } else for(uint32_t i=1;i<objects.size();++i)if(has(i)&&objects[i].identity==identity) {
        check(!target,"ambiguous_material",duplicate);target=i;
    }
    return target;
}
uint32_t find_material_target(const Database& db,std::string_view logical) {
    check(logical.starts_with("materials/")&&logical.ends_with(".mat"),"unsafe_path","material query must be materials/...mat");
    const auto target=db.material_identity_target(resource_id(logical));
    check(target!=0,"material_not_found","material resource identity not found in CDB");
    check(db.type(target)=="LayeredMaterial","unsupported_material_type","query does not resolve to LayeredMaterial terminal root");
    return target;
}
}
namespace {
Json id_json(const sfmat::Identity& id) {return Json::Array{id[0],id[1],id[2]};}
Json ids_json(const std::vector<uint32_t>& ids) {Json::Array a;for(auto id:ids) a.emplace_back(id);return a;}
}
Json inspect_starfield_material(const FileData& input,std::string_view logical_material) {
    using namespace sfmat;
    auto logical=normalize_logical_path(logical_material);
    check(logical.starts_with("materials/")&&logical.ends_with(".mat"),"unsafe_path","material query must be materials/...mat");
    Database db(input);auto identity=resource_id(logical);auto target=find_material_target(db,logical);
    auto subtree=db.subtree(target);std::set<uint32_t> selected;for(auto id:subtree) db.add_bases(id,selected);
    Replay evaluated;Graph projected;std::vector<Event> events;
    for(size_t iteration=0;;++iteration) {
        check(iteration<max_selected,"cdb_budget","typed dependency closure convergence");
        events=db.events(selected);evaluated=replay(db,selected,events);projected=graph(db,evaluated,target);
        if(projected.needed.empty()) break;
        auto before=selected.size();for(auto id:projected.needed) db.add_bases(id,selected);
        check(selected.size()>before,"bad_reference","typed closure cannot progress");
    }
    Json::Array classes,lists,objects,serialized_events,copies,unconsumed;size_t token_count=0,leaves=0;
    for(const auto& [name,c]:db.classes) {
        Json::Array fields;
        for(size_t i=0;i<c.fields.size();++i) {const auto& f=c.fields[i];fields.push_back(Json::Object{{"index",i},{"name",f.name},{"name_ref",f.name_ref},{"type_ref",f.type_ref},{"type",db.resolve(f.type_ref)},{"data_offset",f.native_offset},{"data_size",f.native_size},{"raw_offset",f.offset},{"wire_offset_inference",false}});}
        classes.push_back(Json::Object{{"name",name},{"class_ref",c.ref},{"version",c.version},{"flags",c.flags},{"header_offset",c.offset},{"fields",std::move(fields)}});
    }
    for(const auto& l:db.lists) lists.push_back(Json::Object{{"class_name",l.name},{"ordinal",l.ordinal},{"records_offset",l.offset},{"count",l.count},{"stride",l.stride}});
    auto count_leaves=[&](auto&& self,const Node& n)->size_t {if(!n||n->kind=="opaque-directory")return 0;if(n->kind=="class"||n->kind=="ref") {size_t total=0;for(const auto& c:n->children)total+=self(self,c);return total;}return 1;};
    for(const auto& [id,state]:evaluated.states) {
        const auto& o=db.objects[id];Json::Array components;
        for(const auto& c:state.components) {leaves+=count_leaves(count_leaves,c.value);Json::Array ordinals;for(auto ord:c.ordinals)ordinals.emplace_back(ord);
            Json row=Json::Object{{"class_name",c.name},{"slot",c.slot},{"value",value_json(db,c.value)},{"event_ordinals",std::move(ordinals)}};
            if(c.value&&c.value->kind=="opaque-directory")row["payload_state"]="qualified-directory-opaque";
            components.push_back(std::move(row));}
        auto chain=db.chain(id);
        objects.push_back(Json::Object{{"db_id",id},{"persistent_id",id_json(o.identity)},{"parent_persistent_id",o.stride==33?id_json(o.parent_identity):Json()},{"raw_offset",o.offset},{"stride",o.stride},{"raw_hex",db.hex(o.offset,o.stride)},{"has_data_raw",o.has_data},{"raw_base_db_id",o.raw_base},{"allocation_base",state.allocation_base},{"native_base",state.native_base},{"base_chain",ids_json(chain)},{"actual_terminal_type",db.type(id)},{"terminal_identity",id_json(db.objects[chain.back()].identity)},{"base_resolution",o.base?"earlier_current_object":o.raw_base?"not_present_at_object_allocation":"null"},{"parent_pid_fallback",!o.base&&o.has_data&&o.stride==33?"unresolved_no_prior_database":"not_taken"},{"containment_parent_db_id",o.parent?Json(o.parent):Json()},{"containment_edge_offset",o.edge_offset?Json(o.edge_offset):Json()},{"components",std::move(components)}});
    }
    for(const auto& d:evaluated.events) {
        const auto& e=d.event;const auto& c=db.chunks[e.ordinal];Json::Array operations;token_count+=d.tokens.size();
        for(const auto& t:d.tokens) operations.push_back(Json::Object{{"offset",t.offset},{"width",t.width},{"chunk_ordinal",t.ordinal},{"label",t.label},{"path",t.path},{"encoding",t.encoding},{"value_bits",t.encoding=="byte_string"?Json():Json(t.bits)},{"raw_hex",db.hex(t.offset,t.width)},{"source_reencoding_equal",true}});
        serialized_events.push_back(Json::Object{{"db_id",e.db},{"root_ordinal",e.ordinal},{"root_header_offset",c.offset},{"payload_start",c.payload()},{"payload_bytes",c.size},{"kind",c.tag},{"class_name",e.name},{"wire_key",e.key},{"slot",uint16_t(e.key)},{"source_class_enum",source_enum(e.name)},{"component_info_index",e.component_index},{"component_info_row_offset",e.row_offset},{"epoch",e.epoch},{"value",value_json(db,d.value)},{"operations",std::move(operations)},{"all_consumed_payloads_field_rebuilt",true}});
    }
    for(const auto& e:events) if(evaluated.dispositions.at(e.ordinal)==PayloadDisposition::source_ignored) unconsumed.push_back(Json::Object{{"db_id",e.db},{"root_ordinal",e.ordinal},{"class_name",e.name},{"state","source-ignored root; not decoded or defaulted"}});
    for(const auto& d:evaluated.directory_events)unconsumed.push_back(directory_event_json(db,d));
    check(!evaluated.events.empty()||!evaluated.directory_events.empty(),"unsupported_selected_payload","selection has no consumed component data");
    for(const auto& c:evaluated.copies) copies.push_back(copy_json(c));
    Json::Object chunk_counts;
    std::map<std::string,size_t> counts;for(const auto& c:db.chunks)++counts[c.tag];for(const auto& [tag,count]:counts)chunk_counts.emplace(tag,count);
    auto chain=db.chain(target);
    Json result=Json::Object{
        {"source",Json::Object{{"logical_path",input.source.logical_path},{"physical_path",path_to_utf8(input.source.physical_path)},{"size",input.source.size},{"sha256",input.source.sha256}}},
        {"query",Json::Object{{"logical_material",logical},{"resource_identity",id_json(identity)},{"crc_policy","IEEE reflected polynomial EDB88320, init 0, no final xor"}}},
        {"container",Json::Object{{"version",4},{"chunk_count",db.chunks.size()},{"chunk_counts",std::move(chunk_counts)},{"eof",input.bytes.size()},{"header_extent_closed",true},{"classes",std::move(classes)},{"index_lists",std::move(lists)},{"paired_root_count",db.paired},{"unpaired_root_count",db.unpaired},{"component_epochs",db.epochs},{"ignored_missing_endpoint_edges",db.ignored_edges}}},
        {"selection",Json::Object{{"target_db_id",target},{"target_type",db.type(target)},{"allocation_base_chain",ids_json(chain)},{"containment_subtree",ids_json(subtree)},{"selected_object_count",selected.size()},{"event_count",evaluated.events.size()},{"wire_token_count",token_count},{"effective_nonnull_leaf_count",leaves},{"base_copies",std::move(copies)}}},
        {"objects",std::move(objects)},{"events",std::move(serialized_events)},{"graph",graph_json(projected)},
        {"derived",derived_json(db,evaluated,projected)},{"unconsumed_features",std::move(unconsumed)},
        {"scope",Json::Object{{"single_raw_cdb",true},{"prior_database_loaded",false},{"all_database_classes_supported",false},{"full_ce2_shader",false},{"constructor_defaults_applied",false},{"selected_objects_limit",max_selected},{"field_depth_limit",max_depth},{"selected_events_limit",max_events},{"admitted_file_bytes",512ULL*1024*1024},{"chunk_directory_limit",4*1024*1024},{"aggregate_token_limit",200000},{"retained_provenance_unit_limit",1000000},{"unsupported_selected_semantics","USER/USRD/List/Map/controller or unconsumed bytes fail explicitly"},{"source_vocabulary","bounded pinned material classes; intrinsic roots source-ignored; other selected names explicitly unsupported, never guessed unknown"}}}
    };
    if(!evaluated.directory_events.empty()) {
        Json::Array metadata;for(const auto& d:evaluated.directory_events)metadata.push_back(directory_event_json(db,d));
        result["directory_metadata_events"]=std::move(metadata);
        result["selection"]["directory_opaque_event_count"]=evaluated.directory_events.size();
        result["scope"]["directory_metadata_profile"]="directory-objt-user23-mapc-v1; envelope only, bodies opaque; reference handler no-op, NOT engine semantics";
        result["scope"]["directory_opaque_event_byte_limit"]=max_directory_event_bytes;
        result["scope"]["directory_opaque_replay_byte_limit"]=max_directory_replay_bytes;
        result["scope"]["unsupported_selected_semantics"]="except qualified opaque Directory metadata: USER/USRD/List/Map/controller or unconsumed bytes fail explicitly";
    }
    return result;
}
}
