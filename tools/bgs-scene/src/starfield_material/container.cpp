#include "internal.hpp"
#include <algorithm>
#include <deque>

namespace bgs::scene::sfmat {
namespace {
constexpr std::array<std::string_view,19> builtins{"null","String","List","Map","<ref>","Unknown_-250","Unknown_-249","int8_t","uint8_t","int16_t","uint16_t","int32_t","uint32_t","int64_t","uint64_t","bool","float","double","<unknown>"};
uint32_t crc(std::string_view bytes) {
    uint32_t h=0;
    for(unsigned char c:bytes) { h^=c; for(int i=0;i<8;++i) h=(h>>1)^((h&1)?0xedb88320U:0); }
    return h;
}
}
Identity resource_id(std::string_view input) {
    // BSResourceID constructor, pinned NifSkope 380631a4 bsmatcdb.cpp:12-75.
    // IEEE reflected CRC, initial zero, no final xor; NOT CRC32C.
    std::string path(input);
    for(char& c:path) { if(c>='A'&&c<='Z') c+=32; if(c=='/') c='\\'; }
    auto slash=path.find_last_of('\\'), dot=path.find_last_of('.');
    size_t start=slash==std::string::npos?0:slash+1;
    if(dot==std::string::npos||dot<start) dot=path.size();
    uint32_t ext=0;
    if(dot<path.size()) for(size_t i=0;i<4&&dot+1+i<path.size();++i) ext|=uint32_t(uint8_t(path[dot+1+i]))<<(8*i);
    ext|=(ext>>1)&0x20202020U;
    return {crc(std::string_view(path).substr(start,dot-start)),ext,crc(slash==std::string::npos?std::string_view{}:std::string_view(path).substr(0,slash))};
}
int source_enum(std::string_view name) {
    // Source vocabulary, NOT wire offsets or fixture IDs. bsrefl.cpp:657-729,
    // 380631a408c54f82bfbd70786c75e8bfa4945ecb. This bounded material subset
    // deliberately does not claim every class in that viewer's string table.
    if(name=="BSComponentDB2::ID") return 153;
    if(name=="BSComponentDB::CTName") return 154;
    constexpr std::string_view names[]{"AlphaBlenderSettings","AlphaSettingsComponent","BlendModeComponent","BlendParamFloat","BlenderID","Channel","CollisionComponent","Color","ColorChannelTypeComponent","ColorRemapSettingsComponent","DecalSettingsComponent","DetailBlenderSettings","DetailBlenderSettingsComponent","DistortionComponent","EffectSettingsComponent","EmissiveSettingsComponent","EmittanceSettings","EyeSettingsComponent","FlipbookComponent","FlowSettingsComponent","GlobalLayerDataComponent","GlobalLayerNoiseSettings","HairSettingsComponent","Internal::CompiledDB","Internal::CompiledDB::FilePair","LODMaterialID","LayerID","LayeredEdgeFalloffComponent","LayeredEmissivityComponent","LevelOfDetailSettings","MRTextureFile","MaterialID","MaterialOverrideColorTypeComponent","MaterialParamFloat","MipBiasSetting","MouthSettingsComponent","Offset","OpacityComponent","ParamBool","PhysicsMaterialType","ProjectedDecalSettings","Scale","ShaderModelComponent","ShaderRouteComponent","SourceTextureWithReplacement","StarmapBodyEffectComponent","TerrainSettingsComponent","TerrainTintSettingsComponent","TextureAddressModeComponent","TextureFile","TextureReplacement","TextureResolutionSetting","TextureSetID","TextureSetKindComponent","TranslucencySettings","TranslucencySettingsComponent","UVStreamID","UVStreamParamBool","VegetationSettingsComponent","WaterFoamSettingsComponent","WaterGrimeSettingsComponent","WaterSettingsComponent"};
    if(name.starts_with("BSMaterial::")) for(size_t i=0;i<std::size(names);++i) if(name.substr(12)==names[i]) return int(164+i);
    if(name=="BSBind::ControllerComponent") return 130;
    if(name==directory_type) return 133; // schema vocabulary only; no generic USER decoder
    if(name==directory_component) return 134;
    if(name=="XMFLOAT2") return 1097;
    if(name=="XMFLOAT3") return 1098;
    if(name=="XMFLOAT4") return 1099;
    return 18;
}
uint64_t Database::integer(size_t at,size_t width,size_t end) const {
    check(width<=8 && at<=end && width<=end-at && end<=input.bytes.size(),"malformed_cdb","integer outside chunk");
    uint64_t n=0; for(size_t i=0;i<width;++i) n|=uint64_t(input.bytes[at+i])<<(8*i); return n;
}
std::string Database::hex(size_t at,size_t n) const {
    check(at<=input.bytes.size()&&n<=input.bytes.size()-at,"malformed_cdb","hex range");
    constexpr char digits[]="0123456789abcdef"; std::string s; s.reserve(n*2);
    for(size_t i=0;i<n;++i) { auto b=input.bytes[at+i]; s+=digits[b>>4]; s+=digits[b&15]; } return s;
}
std::string Database::resolve(uint32_t ref) const {
    if(ref>=0xffffff01U&&ref<=0xffffff13U) return std::string(builtins[ref-0xffffff01U]);
    auto it=strings.find(ref); check(it!=strings.end(),"bad_reference","STRT reference is not a string byte boundary"); return it->second;
}
Database::Database(const FileData& data):input(data) {
    const size_t size=data.bytes.size();
    check(size>=24&&size<=512ULL*1024*1024,"cdb_budget","CDB admission is 24 bytes through 512 MiB");
    check(std::string(data.bytes.begin(),data.bytes.begin()+4)=="BETH"&&integer(4,4,size)==8,"malformed_cdb","BETH payload must be eight bytes");
    check(integer(8,4,size)==4,"unsupported_cdb_version","only BETH version 4 is supported");
    size_t count=size_t(integer(12,4,size)); check(count>=2&&count<=(size-16)/8+1,"malformed_cdb","header-inclusive chunk count");
    check(count<=4*1024*1024,"cdb_budget","chunk directory limit");
    size_t at=0,pending=0,total_fields=0;
    for(size_t ordinal=0;ordinal<count;++ordinal) {
        check(at<=size&&size-at>=8,"malformed_cdb","truncated chunk header");
        std::string tag(data.bytes.begin()+at,data.bytes.begin()+at+4);
        check(std::all_of(tag.begin(),tag.end(),[](unsigned char c){return c>=32&&c<127;}),"malformed_cdb","non-ASCII chunk tag");
        size_t n=size_t(integer(at+4,4,size)); check(n<=size-at-8,"malformed_cdb","chunk payload outside file");
        Chunk c{tag,at,n,ordinal}; chunks.push_back(c); at=c.end();
        if(ordinal==0) continue;
        if(ordinal==1) {
            check(tag=="STRT"&&n<=4*1024*1024,"malformed_cdb","second chunk must be bounded STRT");
            for(size_t p=c.payload();p<c.end();) {
                auto e=p; while(e<c.end()&&data.bytes[e]) ++e;
                check(e<c.end()&&strings.size()<100000,"malformed_cdb","STRT termination/count");
                std::string s(data.bytes.begin()+p,data.bytes.begin()+e);
                check(is_valid_utf8(s),"malformed_cdb","invalid UTF-8 declaration"); strings.emplace(uint32_t(p-c.payload()),std::move(s)); p=e+1;
            }
        } else if(pending) {
            check(tag=="CLAS"&&n>=12,"malformed_cdb","TYPE must be followed by CLAS");
            Class def; def.ref=uint32_t(integer(c.payload(),4,c.end())); def.name=resolve(def.ref); def.offset=c.offset;
            def.version=uint32_t(integer(c.payload()+4,4,c.end())); def.flags=uint16_t(integer(c.payload()+8,2,c.end()));
            size_t fields=size_t(integer(c.payload()+10,2,c.end()));
            check(n==12+fields*12&&classes.size()<4096&&(total_fields+=fields)<=65536,"cdb_budget","CLAS size/field budget");
            for(size_t i=0;i<fields;++i) {
                size_t p=c.payload()+12+i*12; Field f; f.offset=p;
                f.name_ref=uint32_t(integer(p,4,c.end())); f.type_ref=uint32_t(integer(p+4,4,c.end()));
                f.name=resolve(f.name_ref); (void)resolve(f.type_ref);
                f.native_offset=uint16_t(integer(p+8,2,c.end())); f.native_size=uint16_t(integer(p+10,2,c.end())); def.fields.push_back(f);
            }
            check(!classes.contains(def.name),"malformed_cdb","duplicate class"); classes.emplace(def.name,std::move(def)); --pending;
        } else if(tag=="TYPE") {
            check(n==4,"malformed_cdb","TYPE width"); pending=size_t(integer(c.payload(),4,c.end())); check(pending<=count-ordinal-1,"malformed_cdb","TYPE count");
        } else if(tag=="CLAS"||tag=="STRT"||tag=="BETH") check(false,"malformed_cdb","unexpected declaration/header");
        else if(tag=="LIST"&&n>=8) {
            auto name=resolve(uint32_t(integer(c.payload(),4,c.end())));
            if(name==object_info||name==component_info||name==edge_info) {
                check(classes.contains(name),"malformed_cdb","index LIST missing schema");
                size_t stride=name==object_info?(classes.at(name).fields.size()>4?33:21):(name==component_info?8:12);
                size_t rows=size_t(integer(c.payload()+4,4,c.end()));
                check(rows<=(n-8)/stride&&n==8+rows*stride&&lists.size()<256,"malformed_cdb","index count/stride");
                lists.push_back({ordinal,c.payload()+8,rows,stride,name});
            }
        }
    }
    check(at==size&&!pending,"malformed_cdb","chunk extent must close at EOF");
    const List* allocation=nullptr;
    for(const auto& l:lists) if(l.name==object_info) { check(!allocation,"unsupported_cdb_epochs","only one ObjectInfo LIST admitted"); allocation=&l; }
    check(allocation!=nullptr,"malformed_cdb","missing ObjectInfo LIST");
    allocation_ordinal=allocation->ordinal;
    uint32_t max_id=0;
    for(size_t i=0;i<allocation->count;++i) { auto id=uint32_t(integer(allocation->offset+i*allocation->stride+12,4,size)); check(id&&id<=0x7fffff,"bad_reference","object ID range"); max_id=std::max(max_id,id); }
    check(uint64_t(max_id+1)*sizeof(Object)<=128ULL*1024*1024,"cdb_budget","object index memory budget"); objects.resize(size_t(max_id)+1);
    for(size_t i=0;i<allocation->count;++i) {
        size_t p=allocation->offset+i*allocation->stride; auto id=uint32_t(integer(p+12,4,size));
        check(!objects[id].offset,"malformed_cdb","duplicate database ID"); auto& o=objects[id]; o.offset=p; o.stride=uint8_t(allocation->stride);
        for(size_t j=0;j<3;++j) o.identity[j]=uint32_t(integer(p+j*4,4,size));
        o.raw_base=uint32_t(integer(p+16,4,size)); o.base=has(o.raw_base)?o.raw_base:0;
        o.has_data=data.bytes[p+allocation->stride-1];
        if(o.stride==33) for(size_t j=0;j<3;++j) o.parent_identity[j]=uint32_t(integer(p+20+j*4,4,size));
        // No prior CDB: parent PID fallback cannot resolve future current rows.
    }
    for(const auto& l:lists) if(l.name==edge_info) for(size_t i=0;i<l.count;++i) {
        size_t p=l.offset+i*12; auto child=uint32_t(integer(p,4,size)),parent=uint32_t(integer(p+4,4,size));
        if(l.ordinal<allocation_ordinal||!has(child)||!has(parent)) {++ignored_edges;continue;}
        auto& o=objects[child]; check(!o.parent,"malformed_cdb","multiple containment parents");
        o.parent=parent; o.edge_offset=p; o.next=objects[parent].first_child; objects[parent].first_child=child;
    }
}
std::vector<uint32_t> Database::chain(uint32_t id) const {
    std::vector<uint32_t> result; std::set<uint32_t> seen;
    while(id) { check(has(id),"bad_reference","base outside object table"); check(seen.insert(id).second,"base_cycle","cyclic allocation base"); check(result.size()<max_depth,"cdb_budget","base depth"); result.push_back(id); id=objects[id].base; } return result;
}
std::string Database::type(uint32_t id) const {
    if(!has(id)) return {}; auto c=chain(id); const auto& p=objects[c.back()].identity;
    // Full terminal root identity, material.cpp:308-333 at pinned 380631a4.
    if(p[1]!=0x0074616d||p[2]!=0x1d95562f) return {};
    switch(p[0]) {case 0x7ea3660c:return "LayeredMaterial";case 0x8ebe84ff:return "Blender";case 0x574a4cf3:return "Layer";case 0x7d1e021b:return "Material";case 0x06f52154:return "TextureSet";case 0x4298bb09:return "UVStream";default:return {};}
}
void Database::add_bases(uint32_t id,std::set<uint32_t>& selected) const {
    for(auto n:chain(id)) { selected.insert(n); check(selected.size()<=max_selected,"cdb_budget","selected object closure"); }
}
std::vector<uint32_t> Database::subtree(uint32_t id) const {
    std::deque<std::pair<uint32_t,size_t>> q{{id,0}}; std::set<uint32_t> seen; std::vector<uint32_t> result;
    while(!q.empty()) { auto [n,depth]=q.front(); q.pop_front(); check(has(n),"bad_reference","containment endpoint"); check(seen.insert(n).second,"containment_cycle","cyclic containment"); check(seen.size()<=max_selected&&depth<max_depth,"cdb_budget","containment depth/count"); result.push_back(n);
        size_t siblings=0; for(auto child=objects[n].first_child;child;child=objects[child].next) {check(++siblings<=max_selected&&q.size()<max_selected,"containment_cycle","containment frontier"); q.emplace_back(child,depth+1);} }
    return result;
}
std::vector<Event> Database::scan_events(const std::set<uint32_t>& selected) {
    std::vector<const List*> prefix; size_t index=0,count=0,epoch=0; paired=unpaired=epochs=0; std::vector<Event> result;
    std::map<size_t,const List*> controls; for(const auto& l:lists) controls.emplace(l.ordinal,&l);
    Event* last=nullptr;
    for(const auto& c:chunks) {
        auto ctl=controls.find(c.ordinal);
        if(ctl!=controls.end()) {
            last=nullptr; if(ctl->second->name==component_info) {prefix.push_back(ctl->second); index=0;count=ctl->second->count;epoch=epochs++;} continue;
        }
        if(c.tag=="OBJT"||c.tag=="DIFF") {
            last=nullptr;
            check(c.size>=4,"malformed_cdb","root missing type"); auto ref=uint32_t(integer(c.payload(),4,c.end())); auto name=resolve(ref);
            if(index>=count) {++unpaired;continue;} ++paired;
            size_t local=index; const List* row=nullptr;
            // Append storage, reset counter, address prefix (bsmatcdb.cpp:831-840).
            for(auto l:prefix) { if(local<l->count) {row=l;break;} local-=l->count; }
            check(row!=nullptr,"bad_reference","component epoch prefix"); size_t p=row->offset+local*8;
            auto db=uint32_t(integer(p,4,input.bytes.size())),key=uint32_t(integer(p+4,4,input.bytes.size()));
            if(selected.contains(db)) {
                check(result.size()<max_events,"cdb_budget","selected event count");
                const bool intrinsic=ref>=0xffffff01U&&ref<=0xffffff13U;
                // Intrinsic roots are definitely source-ignored (enum <=18).
                // For a name outside the bounded source vocabulary we cannot
                // prove source findString()==Unknown. Fail, never guess skip.
                Event event{c.ordinal,index,p,epoch,db,key,ref,name,intrinsic||c.ordinal<allocation_ordinal,{}};
                if(!(c.ordinal<allocation_ordinal||intrinsic||source_enum(name)>18))
                    throw Error("unsupported_source_vocabulary","selected root is outside the pinned material vocabulary",payload_event_context(*this,event));
                result.push_back(std::move(event));last=&result.back();
            } ++index;
        } else if(c.tag=="TYPE"||c.tag=="CLAS"||c.tag=="BETH"||c.tag=="STRT") last=nullptr;
        else if(last) {check(last->auxiliary.size()<512,"cdb_budget","selected auxiliaries");last->auxiliary.push_back(c.ordinal);}
    } return result;
}
void Database::build_event_index() {
    // Keep a compact source span, not a decoded payload or a string per event.
    // An auxiliary is contiguous until the following root/control/declaration.
    constexpr size_t max_indexed_events=2*1024*1024;
    std::vector<IndexedEvent> rows;
    size_t control=0,index=0,count=0,epoch=0,prefix_count=0;
    std::vector<const List*> prefix;
    IndexedEvent* last=nullptr;
    paired=unpaired=epochs=0;
    for(const auto& c:chunks) {
        if(control<lists.size()&&lists[control].ordinal==c.ordinal) {
            const auto& list=lists[control++]; last=nullptr;
            if(list.name==component_info) {prefix.push_back(&list);index=0;count=list.count;epoch=epochs++;prefix_count+=count;}
            continue;
        }
        if(c.tag=="OBJT"||c.tag=="DIFF") {
            last=nullptr;
            check(c.size>=4,"malformed_cdb","root missing type");
            const auto ref=uint32_t(integer(c.payload(),4,c.end()));
            check((ref>=0xffffff01U&&ref<=0xffffff13U)||strings.contains(ref),
                  "bad_reference","STRT reference is not a string byte boundary");
            if(index>=count){++unpaired;continue;} ++paired;
            size_t local=index;const List* row=nullptr;
            for(auto l:prefix){if(local<l->count){row=l;break;}local-=l->count;}
            check(index<prefix_count&&row!=nullptr,"bad_reference","component epoch prefix");
            const auto p=row->offset+local*8;
            const auto db=uint32_t(integer(p,4,input.bytes.size())),key=uint32_t(integer(p+4,4,input.bytes.size()));
            check(rows.size()<max_indexed_events,"cdb_budget","event index budget");
            rows.push_back({uint32_t(c.ordinal),uint32_t(index++),uint32_t(p),uint32_t(epoch),db,key,ref,0});
            last=&rows.back();
        } else if(c.tag=="TYPE"||c.tag=="CLAS"||c.tag=="BETH"||c.tag=="STRT")last=nullptr;
        else if(last)++last->auxiliary;
    }
    std::sort(rows.begin(),rows.end(),[](const auto& a,const auto& b){
        return a.db!=b.db?a.db<b.db:a.ordinal<b.ordinal;
    });
    event_index=std::move(rows);
}
std::vector<Event> Database::events(const std::set<uint32_t>& selected) {
    if(!index_attempted) {
        index_attempted=true;
        try {build_event_index();index_valid=true;}
        catch(const Error&) {
            // The legacy scan may fail on an earlier *selected* event before a
            // later structural error. Preserve that diagnostic and its context.
        }
    }
    if(!index_valid)return scan_events(selected);
    std::vector<const IndexedEvent*> hits;
    for(auto id:selected) {
        auto it=std::lower_bound(event_index.begin(),event_index.end(),id,
            [](const IndexedEvent& e,uint32_t db){return e.db<db;});
        for(;it!=event_index.end()&&it->db==id;++it) {
            if(hits.size()==max_events)return scan_events(selected); // preserve earlier selected error precedence
            hits.push_back(&*it);
        }
    }
    std::sort(hits.begin(),hits.end(),[](const auto* a,const auto* b){return a->ordinal<b->ordinal;});
    std::vector<Event> result;result.reserve(hits.size());
    for(auto row:hits) {
        const bool intrinsic=row->ref>=0xffffff01U&&row->ref<=0xffffff13U;
        Event e{row->ordinal,row->component_index,row->row_offset,row->epoch,row->db,row->key,row->ref,
            resolve(row->ref),intrinsic||row->ordinal<allocation_ordinal,{}};
        if(!e.ignored&&source_enum(e.name)<=18)
            throw Error("unsupported_source_vocabulary","selected root is outside the pinned material vocabulary",payload_event_context(*this,e));
        check(row->auxiliary<=512,"cdb_budget","selected auxiliaries");
        e.auxiliary.reserve(row->auxiliary);
        for(size_t i=1;i<=row->auxiliary;++i)e.auxiliary.push_back(e.ordinal+i);
        result.push_back(std::move(e));
    }
    return result;
}
}
