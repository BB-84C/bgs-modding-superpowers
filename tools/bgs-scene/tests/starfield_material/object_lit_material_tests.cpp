// Memory-only public API controls. No native execution is claimed by this file.
#include "bgs_scene/lit_asset.hpp"
#include "lit_material_fixture.hpp"
#include "directory_metadata_fixture.hpp"
#include <cmath>
#include <iostream>
#include <limits>
#include <type_traits>

using namespace lit_fixture;
namespace {
size_t checks{};
void require(bool ok,const char* why) {++checks;if(!ok)throw std::runtime_error(why);}
bool close_to(float a,float b) {return std::abs(a-b)<0.0000003f;}
// Test spells out the frozen expression without calling the product helper.
float expected_linear(float c) {
    volatile float c2=c*c;
    volatile float a=c2*-0.13984761f;
    volatile float b=c*0.58740202f;
    volatile float d=b+0.50849240f;
    volatile float e=a+d;
    volatile float g=e*c2;
    volatile float h=c*0.04395319f;
    return g+h;
}
StarfieldLitMaterial object_project(LitTiny& t,StarfieldBaseMapContext ctx=context()) {
    auto f=t.build();const StarfieldLitMaterialRequest req{std::string(query),ctx};
    auto result=project_starfield_object_lit_materials(f,std::span(&req,1));
    require(result.size()==1&&result[0].base.source.sha256==f.source.sha256,"one owned projection with actual CDB source");
    return std::move(result[0]);
}
template<class F>void rejects(F&& fn,std::string_view code="unsupported_starfield_lit_material",size_t ordinal=0) {
    try {fn();}catch(const Error& e) {
        require(e.code()==code,"wrong typed error");
        if(code!="invalid_arguments"&&code!="malformed_cdb") {
            const auto text=e.context().dump();
            require(text.find("\"request_ordinal\":"+std::to_string(ordinal))!=std::string::npos,"request ordinal missing from batch error");
            require(text.find("logical_material")!=std::string::npos&&text.find("cause")!=std::string::npos,"original cause/material missing from error");
        }
        return;
    }
    throw std::runtime_error("unsupported object material accepted");
}
void tint(LitTiny& t,std::initializer_list<float> rgba,std::string_view mode="Lerp") {
    t.add(102,t.color,floats(rgba));t.add(102,t.mode,string(mode));
}
void erase_color_file(LitTiny& t) {t.path(0,"");}
// All mutations are to this test's owned in-memory CDB fixture bytes.
void insert_base(Tiny& t,uint32_t derived,uint32_t parent,uint32_t terminal_base) {
    auto& bytes=t.f.body.front().second;size_t row_found=0;
    for(size_t row=8;row+21<=bytes.size();row+=21) {
        uint32_t id=0;for(unsigned i=0;i<4;++i)id|=uint32_t(bytes[row+12+i])<<(8*i);
        if(id==derived) {row_found=row;for(unsigned i=0;i<4;++i)bytes[row+16+i]=uint8_t(parent>>(8*i));}
    }
    require(row_found!=0,"derived fixture row missing");
    uint32_t count=0;for(unsigned i=0;i<4;++i)count|=uint32_t(bytes[4+i])<<(8*i);
    for(unsigned i=0;i<4;++i)bytes[4+i]=uint8_t((count+1)>>(8*i));
    const auto row=Fixture::object({parent,8,9},parent,terminal_base);
    bytes.insert(bytes.begin()+std::ptrdiff_t(row_found),row.begin(),row.end());
}
void add_alias(LitTiny& t,std::string_view logical,uint32_t id) {
    auto& bytes=t.f.body.front().second;uint32_t count=0;
    for(unsigned i=0;i<4;++i)count|=uint32_t(bytes[4+i])<<(8*i);
    for(unsigned i=0;i<4;++i)bytes[4+i]=uint8_t((count+1)>>(8*i));
    append(bytes,Fixture::object(resource_id(logical),id,1));t.add(id,t.layer,word(101));
}
// Exact, memory-only v1 wire fixture built from existing Fixture primitives.
// It does not depend on the parallel codec lane's fixture helper API. Native
// layouts fingerprint declarations only; they never determine wire widths.
struct ObjectControllerTiny : LitTiny {
    uint32_t controllers{};
    bool include_list=true;
    uint32_t element_type=0xffffff01U,mapping_count=0;
    uint8_t random_offset=0;
    ObjectControllerTiny() {
        controllers=f.str("BSBind::Controllers");
        Bytes root=word(controller);put(root,0);put(root,0,2);put(root,1,2);
        put(root,f.str("upControllers"));put(root,0xffffff05U);put(root,0,2);put(root,8,2);
        bool replaced=false;
        for(auto& [tag,body]:f.declarations) {
            if(tag=="CLAS"&&body.size()>=4) {
                uint32_t ref=0;for(size_t i=0;i<4;++i)ref|=uint32_t(body[i])<<(8*i);
                if(ref==controller) {body=root;replaced=true;}
            }
        }
        require(replaced,"Controller declaration missing from owned fixture");
        Bytes target=word(controllers);put(target,0);put(target,0,2);put(target,2,2);
        put(target,f.str("MappingsA"));put(target,0xffffff03U);put(target,0,2);put(target,24,2);
        put(target,f.str("UseRandomOffset"));put(target,0xffffff10U);put(target,24,2);put(target,1,2);
        f.declarations.emplace_back("CLAS",std::move(target));
    }
    void controller_event(uint32_t db=100,uint16_t slot=0,bool first=false) {
        Bytes body=word(controllers);put(body,random_offset,1);
        Entry e{db,slot,controller,std::move(body),false};
        if(first)entries.insert(entries.begin(),std::move(e));else entries.push_back(std::move(e));
    }
    FileData build() {
        std::vector<std::pair<uint32_t,uint32_t>> rows;for(const auto& e:entries)rows.emplace_back(e.db,e.key);
        f.components(rows);
        for(const auto& e:entries) {
            f.event(e.ref,e.bytes,e.diff);
            if(e.ref==controller&&include_list) {Bytes body=word(element_type);put(body,mapping_count);f.body.emplace_back("LIST",std::move(body));}
        }
        return f.build();
    }
};
// v2 controls keep the accepted v1 builder/OBJT fixture unchanged. Empty DIFF
// wire is only the root type (Fixture::event) plus the exact ffff sentinel.
struct ObjectControllerDiffTiny : ObjectControllerTiny {
    bool diff_aux=false;
    void empty_diff(uint32_t db=100,uint16_t sentinel=0xffff,uint16_t slot=0,bool first_for_owner=false) {
        Entry e{db,slot,controller,word(sentinel,2),true};
        if(first_for_owner)entries.insert(std::find_if(entries.begin(),entries.end(),[&](const Entry& old){return old.db==db;}),std::move(e));
        else entries.push_back(std::move(e));
    }
    FileData build() {
        auto output=f;std::vector<std::pair<uint32_t,uint32_t>> rows;
        for(const auto& e:entries)rows.emplace_back(e.db,e.key);
        output.components(rows);
        for(const auto& e:entries) {
            output.event(e.ref,e.bytes,e.diff);
            if(e.ref==controller&&((!e.diff&&include_list)||(e.diff&&diff_aux))) {
                Bytes body=word(element_type);put(body,mapping_count);output.body.emplace_back("LIST",std::move(body));
            }
        }
        return output.build();
    }
};
std::set<uint32_t> controller_root_closure(Database& db) {
    std::set<uint32_t> ids;db.add_bases(100,ids);return ids;
}
template<class F>void controller_diff_batch_rejects(F&& fn,size_t ordinal=0,std::string_view code="unsupported_empty_controller_diff") {
    try {fn();}catch(const Error& error) {
        // Pin the actual A implementation's typed cause. Incidental malformed
        // CDB/lookup/DDS failures cannot stand in for Controller qualification.
        require(error.code()==code,"v2 rejection was not the expected Controller qualification gate");
        const auto text=error.context().dump();
        require(text.find("\"request_ordinal\":"+std::to_string(ordinal))!=std::string::npos&&text.find("cause_code")!=std::string::npos,"v2 failure lost typed cause/batch ordinal");return;
    }
    throw std::runtime_error("unsupported v2 Controller event accepted");
}
std::vector<StarfieldLitMaterial> diff_object_project(const FileData& file) {
    const StarfieldLitMaterialRequest request{std::string(query),context()};
    return project_starfield_object_lit_materials(file,std::span(&request,1));
}
StarfieldLitMaterial controller_project(ObjectControllerTiny& t) {
    auto file=t.build();const StarfieldLitMaterialRequest request{std::string(query),context()};
    auto out=project_starfield_object_lit_materials(file,std::span(&request,1));
    require(out.size()==1,"qualified Controller object batch must return exactly one material");
    return std::move(out[0]);
}
template<class F>void controller_batch_rejects(F&& fn,size_t ordinal=0,std::string_view code="unsupported_empty_controller") {
    try {fn();}catch(const Error& e) {
        // Pin the actual codec cause, not an unrelated malformed fixture/lookup.
        const auto text=e.context().dump();
        require(e.code()==code&&text.find("\"request_ordinal\":"+std::to_string(ordinal))!=std::string::npos,"Controller rejection lost typed cause/request ordinal");
        require(text.find("cause_code")!=std::string::npos&&text.find("logical_material")!=std::string::npos,"Controller rejection lost batch context");return;
    }
    throw std::runtime_error("unsupported Controller/profile material accepted");
}
void modes_and_precision() {
    static_assert(uint32_t(LitColorOperation::identity)==0&&uint32_t(LitColorOperation::multiply)==1&&uint32_t(LitColorOperation::lerp)==2);
    LitTiny m;tint(m,{0.744325995f,0.23456789f,0.949995995f,0},"Multiply");auto a=object_project(m);
    require(a.color_transform.operation==LitColorOperation::multiply,"raw Multiply=0 must map to operation1, not identity");
    require(close_to(a.color_transform.linear_tint[0],expected_linear(0.744325995f)),"Material tint must use viewer polynomial");
    // Binary32 golden calculated from the frozen expression with independent
    // Python struct-rounding, not from a C++ product run or IEC gamma curve.
    require(std::bit_cast<uint32_t>(a.color_transform.linear_tint[0])==0x3f03841eU,"viewer polynomial float order changed");
    const float quantized=std::round(0.744325995f*255)/255;
    require(std::abs(a.color_transform.linear_tint[0]-expected_linear(quantized))>0.00001f,"Material tint must NOT pack to RGBA8");
    require(a.color_transform.linear_tint[3]==0&&a.base.alpha==1,"Multiply alpha is not opacity");
    for(float weight:{0.0f,0.25f,1.0f}) {
        LitTiny l;tint(l,{0.2f,0.4f,0.8f,weight});auto b=object_project(l);
        require(b.color_transform.operation==(weight==0?LitColorOperation::identity:LitColorOperation::lerp),"Lerp endpoint/operation translation");
        if(weight)require(b.color_transform.linear_tint[3]==weight&&close_to(b.color_transform.linear_tint[2],expected_linear(0.8f)),"float Lerp weight and RGB preserved");
        else require(b.color_transform.linear_tint==std::array<float,4>{1,1,1,0},"identity transform must be canonical");
        require(b.base.alpha==1&&!b.base.alpha_blend&&!b.base.alpha_test,"tint alpha is not surface transparency");
    }
    LitTiny identity;tint(identity,{1,1,1,0.7f},"Multiply");auto canonical=object_project(identity);
    require(canonical.color_transform.operation==LitColorOperation::identity&&canonical.color_transform.linear_tint==std::array<float,4>{1,1,1,0},"Multiply white skips shader arithmetic");
    LitTiny clamp;tint(clamp,{-1,2,0.1234567f,2});auto bounded=object_project(clamp);
    require(bounded.color_transform.linear_tint[0]==0&&close_to(bounded.color_transform.linear_tint[1],expected_linear(1))&&bounded.color_transform.linear_tint[3]==1,"finite tint clamps before conversion");
    for(float bad:{std::numeric_limits<float>::quiet_NaN(),std::numeric_limits<float>::infinity(),-std::numeric_limits<float>::infinity()}) {
        LitTiny f;tint(f,{bad,1,1,0});rejects([&]{object_project(f);});
    }
    // Owner ruling 2026-12-10: a vertex-color tint dependency is recorded, not refused; the base
    // color is projected unmodulated because LocalMaterial carries no vertex colors.
    LitTiny vertex;vertex.bool_value(102,true);const auto vertex_out=object_project(vertex);
    require(vertex_out.evidence.dump().find("vertex_tint_admitted_unmodulated")!=std::string::npos,
            "admitted vertex tint was not recorded");
    LitTiny mode;tint(mode,{1,1,1,0},"Vertex_Color.No_Gamma");rejects([&]{object_project(mode);});
}
void constants_and_file_priority() {
    LitTiny c;erase_color_file(c);c.replacement_value(0,true,{0.2f,0.1234567f,0.5f,0.25f});auto out=object_project(c);
    require(out.bindings[0].kind==LitBindingKind::authored_constant&&out.bindings[0].logical_path.empty()&&out.base.diffuse_logical.empty(),"authored color needs no fabricated file");
    require(std::bit_cast<uint32_t>(out.bindings[0].constant[0])==0x3d09a63cU,"packed .2 color must use frozen polynomial, not IEC");
    require(close_to(out.bindings[0].constant[0],expected_linear(51.0f/255))&&close_to(out.bindings[0].constant[1],expected_linear(31.0f/255)),"replacement must pack then polynomial, unlike Material tint");
    require(close_to(out.bindings[0].constant[2],expected_linear(128.0f/255))&&out.bindings[0].constant[3]==64.0f/255,"replacement RGBA8 nearest-even and alpha retained");
    const auto evidence=out.bindings[0].evidence.dump();require(evidence.find("DDSTexture16")!=std::string::npos&&evidence.find("value_bits")!=std::string::npos,"constant source/conversion bits missing");
    LitTiny enabled;erase_color_file(enabled);enabled.replacement_value(0,true,{0.2f,0.2f,0.2f,1});enabled.null_value(103,enabled.replacement);require(object_project(enabled).bindings[0].kind==LitBindingKind::authored_constant,"null Enabled must retain prior true");
    LitTiny mix;erase_color_file(mix);mix.replacement_value(0,true,{0.2f,0.4f,0.6f,1});tint(mix,{0.1234567f,0.744325995f,0.3f,0.25f});auto mixed=object_project(mix);
    require(mixed.bindings[0].kind==LitBindingKind::authored_constant&&mixed.color_transform.operation==LitColorOperation::lerp&&mixed.color_transform.linear_tint[3]==0.25f,"packed base constant and unquantized float tint coexist independently");
    require(close_to(mixed.bindings[0].constant[0],expected_linear(51.0f/255))&&close_to(mixed.color_transform.linear_tint[0],expected_linear(0.1234567f)),"do not mix base packing with float tint conversion");
    LitTiny real;tint(real,{0.3f,0.4f,0.5f,1});real.replacement_value(0,true,{1,1,1,1});auto r=object_project(real);
    require(r.bindings[0].kind==LitBindingKind::texture&&!r.base.diffuse_logical.empty(),"even Lerp1 cannot replace a nonempty file with constant");
    // Projection has no IO: assembly must still load this named file even at
    // Lerp1; loader missing-file rejection is the other lane's acceptance seam.
    LitTiny order;order.path(0,"tests/file.dds");order.replacement_value(0,true,{0.2f,0.2f,0.2f,1});order.path(0,"");
    require(object_project(order).bindings[0].kind==LitBindingKind::authored_constant,"effective MR empty clears prior path in component order");
}

// Owner ruling 2026-12-10: a colour slot with neither a DDS nor an enabled authored replacement is
// a constant-colour surface. Refusing it dropped whole objects from the scene, so it is projected
// with a neutral white base colour (which the Layer0 tint transform still modulates) and the
// degradation is recorded. The colour is never claimed to be observed.
void constant_color_surface() {
    auto check=[](StarfieldLitMaterial& out,const char* why) {
        require(out.bindings[0].kind==LitBindingKind::authored_constant,why);
        require(out.bindings[0].logical_path.empty()&&out.base.diffuse_logical.empty(),"constant-colour surface has no file");
        for(int i=0;i<4;++i)require(out.bindings[0].constant[i]==1.0f,"neutral white base colour");
        const auto evidence=out.evidence.dump();
        require(evidence.find("\"constant_color_surface\":true")!=std::string::npos,"constant-colour admission not recorded");
        require(out.bindings[0].evidence.dump().find("diagnostic neutral white")!=std::string::npos,
                "neutral colour must be labelled, not presented as observed");
    };
    LitTiny missing;erase_color_file(missing);auto m=object_project(missing);check(m,"no colour file and no replacement must project");
    LitTiny disabled;erase_color_file(disabled);disabled.replacement_value(0,false,{1,1,1,1});auto d=object_project(disabled);check(d,"disabled replacement must project");
    LitTiny null;erase_color_file(null);null.null_enabled(0,{1,1,1,1});auto n=object_project(null);check(n,"null Enabled retaining false must project");
    LitTiny cleared;erase_color_file(cleared);cleared.replacement_value(0,true,{1,1,1,1});cleared.replacement_value(0,false,{1,1,1,1});auto c2=object_project(cleared);check(c2,"enabled-then-disabled replacement must project");
    // The tint transform is still the material's own value and stays independent of the constant.
    LitTiny tinted;erase_color_file(tinted);tint(tinted,{0.3f,0.4f,0.5f,1});auto t=object_project(tinted);
    require(t.bindings[0].constant[0]==1.0f&&t.color_transform.operation==LitColorOperation::lerp&&t.color_transform.linear_tint[3]==1.0f,
            "constant base colour and the material tint transform coexist");
}
void inherited_nulls_and_order() {
    LitTiny t;insert_base(t,102,108,4);
    t.entries.insert(t.entries.begin(),{108,0,t.color,floats({0.744325995f,0.5f,0.2f,0.25f}),false});
    t.entries.insert(t.entries.begin()+1,{108,0,t.mode,string("Multiply"),false});
    // First 102 event (TextureSetID) copies the inherited tint/mode; omitted
    // fields in subsequent DIFFs are null/no-write, not constructor resets.
    t.null_value(102,t.color);t.null_value(102,t.mode);auto out=object_project(t);
    require(out.color_transform.operation==LitColorOperation::multiply&&close_to(out.color_transform.linear_tint[0],expected_linear(0.744325995f)),"inherited null tint/mode must survive copy chronology");
    require(out.color_transform.evidence.dump().find("inheritance")!=std::string::npos,"inherited raw provenance lost");
    LitTiny fresh_null;fresh_null.null_value(102,fresh_null.color);fresh_null.null_value(102,fresh_null.mode);
    require(object_project(fresh_null).color_transform.operation==LitColorOperation::identity,"fresh null leaves reference constructor Lerp alpha0");
    LitTiny inherited_repl;insert_base(inherited_repl,103,108,5);
    inherited_repl.entries.erase(std::remove_if(inherited_repl.entries.begin(),inherited_repl.entries.end(),[](const Tiny::Entry& e){return e.db==103;}),inherited_repl.entries.end());
    Bytes color=word(1,1);append(color,floats({0.2f,0.2f,0.2f,1}));inherited_repl.add(108,inherited_repl.replacement,color);
    inherited_repl.null_value(103,inherited_repl.replacement);auto constant=object_project(inherited_repl);
    require(constant.bindings[0].kind==LitBindingKind::authored_constant&&close_to(constant.bindings[0].constant[0],expected_linear(0.2f)),"inherited enabled replacement with null DIFF survives");
}
void curvature_and_strict_policy() {
    LitTiny paint;Bytes enabled_only=word(0,2);put(enabled_only,1,1);put(enabled_only,0xffff,2);
    paint.add(103,paint.replacement,enabled_only,9,true); // Enabled=true, Color raw null.
    auto out=object_project(paint);const auto e=out.evidence.dump();
    require(e.find("reference-viewer-unconsumed-curvature")!=std::string::npos&&e.find("4286611584")!=std::string::npos,"slot9 null color needs explicit default packed 0xFF808080 evidence");
    require(e.find("game_shader_claim\":false")!=std::string::npos&&e.find("source_order")!=std::string::npos,"slot9 scope/order must be explicit");
    LitTiny explicit_color;explicit_color.replacement_value(9,true,{0.1f,0.2f,0.3f,1});require(object_project(explicit_color).evidence.dump().find("value_bits")!=std::string::npos,"slot9 authored bits retained");
    LitTiny slot9path;slot9path.path(9,"tests/curvature.dds");rejects([&]{object_project(slot9path);});
    LitTiny slot9both;slot9both.path(9,"tests/curvature.dds");slot9both.replacement_value(9,true,{0.1f,0.2f,0.3f,1});rejects([&]{object_project(slot9both);});
    for(uint16_t slot:{2,6,7,8,10,20}) {
        // Slice 5: an extra-channel replacement is recorded and ignored, not a refusal; the
        // object color binding must still come from the sampled color slot.
        LitTiny active;active.replacement_value(slot,true,{1,1,1,1});
        auto out=object_project(active);
        const auto evidence=out.evidence.dump();
        require(evidence.find("ignored_unconsumed_channels")!=std::string::npos&&
                evidence.find("unconsumed extra channel")!=std::string::npos,
                "ignored extra channel replacement was not recorded");
        require(!out.bindings[0].logical_path.empty()||out.bindings[0].kind!=LitBindingKind::texture,
                "ignored extra channel replacement changed the color binding");
    }
    LitTiny layer(true);layer.bool_value(105,false);rejects([&]{object_project(layer);});
    LitTiny emission;emission.add(100,emission.layered_emissive,word(1,1));rejects([&]{object_project(emission);});
    LitTiny emission2;emission2.add(100,emission2.emissive,word(1,1));rejects([&]{object_project(emission2);});
    // Owner ruling 2026-12-10: opacity-flagged materials are admitted and recorded.
    LitTiny alpha;alpha.has_opacity(true);const auto alpha_out=object_project(alpha);
    require(alpha_out.evidence.dump().find("\"opacity_admitted_as_opaque\":true")!=std::string::npos,
            "admitted object opacity was not recorded");
    LitTiny shader;shader.shader_value("Unknown");rejects([&]{object_project(shader);});
    LitTiny skin;skin.shader_value("Skin5Layer");rejects([&]{object_project(skin);});
    LitTiny controller;controller.add(103,controller.controller,{});rejects([&]{object_project(controller);},"unsupported_empty_controller");
}
void glass_export_projection() {
    for(const auto shader:{"TranslucentTwoSided1Layer","TranslucentThin1Layer"}) {
        LitTiny t;t.shader_value(shader);t.path(0,"tests/canopy_color.dds");
        auto file=t.build();StarfieldLitMaterialRequest req{std::string(query),context()};
        std::shared_ptr<Database> cache;
        auto projected=detail::project_starfield_object_surface_materials_cached(file,std::span(&req,1),cache);
        const auto& leaf=std::get<StarfieldLitMaterial>(projected.at(0));
        require(!leaf.base.preview_alpha_blend&&leaf.base.z_write&&leaf.degradation_reason!="glass_projected_approx"&&
            leaf.bindings[0].kind==LitBindingKind::texture&&leaf.bindings[0].logical_path=="textures/tests/canopy_color.dds",
            "generic translucency is not proof of glass and must retain the authored colour page");
    }
    for(bool authored:{false,true}) {
        LitTiny t;t.shader_value("1LayerEffectGlass");
        t.path(0,"tests/structural_metal_color.dds");
        if(authored) {
            std::erase_if(t.f.declarations,[&](const auto& d){
                if(d.first!="CLAS"||d.second.size()<4)return false;
                uint32_t ref{};for(unsigned i=0;i<4;++i)ref|=uint32_t(d.second[i])<<(i*8);
                return ref==t.effect;
            });
            const auto effect=t.f.cls("BSMaterial::EffectSettingsComponent",{{"MaterialOverallAlpha",0xffffff11U},
                {"IsGlass",0xffffff10U},{"FalloffStartOpacity",0xffffff11U},{"UseFallOff",0xffffff10U}});
            Bytes values=floats({.8f});append(values,word(1,1));append(values,floats({.25f}));append(values,word(1,1));
            t.add(100,effect,values);
        }
        auto file=t.build();StarfieldLitMaterialRequest req{std::string(query),context()};
        std::shared_ptr<Database> cache;
        auto projected=detail::project_starfield_object_surface_materials_cached(file,std::span(&req,1),cache);
        const auto& glass=std::get<StarfieldLitMaterial>(projected.at(0));
        require(glass.base.preview_alpha_blend&&glass.base.alpha_blend&&!glass.base.z_write&&glass.base.z_test,
            "glass takes the ordered alpha blend, not the opaque arm");
        require(close_to(glass.base.alpha,authored?.2f:.35f),"glass takes authored face-on opacity or declared approximation");
        require(glass.degradation_reason=="glass_projected_approx"&&glass.base.diffuse_logical.empty()&&
            glass.bindings[0].kind==LitBindingKind::authored_constant&&glass.bindings[0].logical_path.empty(),
            "structural albedo is never used as the glass color");
    }
}
void batch_and_legacy() {
    LitTiny t;constexpr auto alias="materials/tests/second.mat";add_alias(t,alias,200);auto file=t.build();
    const std::vector<StarfieldLitMaterialRequest> reqs{{alias,context()},{std::string(query),context()},{alias,context()}};
    const auto outputs=project_starfield_object_lit_materials(file,reqs);
    require(outputs.size()==3&&outputs[0].evidence.dump().find(alias)!=std::string::npos&&outputs[1].evidence.dump().find(query)!=std::string::npos,"batch must preserve request order and own evidence");
    require(outputs[0].evidence==outputs[2].evidence,"duplicate request uses fresh local consumer, not accumulated state");
    auto invalid=reqs;invalid[1].context.uv1_count=0;bool returned=false;
    rejects([&]{auto impossible=project_starfield_object_lit_materials(file,invalid);(void)impossible;returned=true;},"unsupported_starfield_lit_material",1);
    require(!returned,"later request failure must not return partial success");
    auto repeated=reqs;repeated[2].context.static_lighting_property=false;
    rejects([&]{project_starfield_object_lit_materials(file,repeated);},"unsupported_starfield_lit_material",2);
    FileData empty;rejects([&]{project_starfield_object_lit_materials(empty,{});},"invalid_arguments");
    std::vector<StarfieldLitMaterialRequest> excessive(4097);rejects([&]{project_starfield_object_lit_materials(empty,excessive);},"invalid_arguments");
    auto not_found=reqs;not_found[1].logical_material="materials/tests/absent.mat";
    // The target lookup's original typed error is retained in the wrapper.
    try {project_starfield_object_lit_materials(file,not_found);throw std::runtime_error("missing batch material accepted");}
    catch(const Error& e) {const auto message=e.context().dump();require(message.find("\"request_ordinal\":1")!=std::string::npos&&message.find(not_found[1].logical_material)!=std::string::npos,"lookup failure lost per-request context");}
    // Legacy APIs retain their earlier policy and JSON. New transform stays
    // default identity with null evidence; the new entry is the ONLY opt-in.
    const auto old=project_starfield_lit_material(file,query,context());
    require(old.color_transform.operation==LitColorOperation::identity&&old.color_transform.linear_tint==std::array<float,4>{1,1,1,0}&&old.color_transform.evidence==Json{},"old constructor/metadata extended accidentally");
    require(old.evidence.dump().find("color_transform")==std::string::npos,"legacy metadata must not acquire new color evidence");
    LitTiny tint_old;tint(tint_old,{0.4f,0.5f,0.6f,0.25f});auto f=tint_old.build();
    try {project_starfield_lit_material(f,query,context());throw std::runtime_error("old lit tint policy relaxed");}catch(const Error& e){require(e.code()=="unsupported_starfield_lit_material","old lit error changed");}
    try {project_starfield_base_map(f,query,context());throw std::runtime_error("old base-map tint policy relaxed");}catch(const Error& e){require(e.code()=="unsupported_starfield_base_map","old base-map error changed");}
    LitTiny constant_old;erase_color_file(constant_old);constant_old.replacement_value(0,true,{0.2f,0.2f,0.2f,1});auto cf=constant_old.build();
    try {project_starfield_lit_material(cf,query,context());throw std::runtime_error("old lit DDS-only policy relaxed");}catch(const Error& e){require(e.code()=="unsupported_starfield_lit_material","old constant error changed");}
    LitTiny unused;unused.replacement_value(0,true,{0.5f,0.5f,0.5f,1});auto uf=unused.build();auto legacy=project_starfield_lit_material(uf,query,context());
    const float encoded=128.0f/255.0f;const float iec=std::pow((encoded+0.055f)/1.055f,2.4f);
    require(legacy.bindings[0].constant[0]==iec,"legacy unused texture constant must retain IEC computation");
    // Slice 5: slot9 extra channels are recorded and ignored in the legacy (non-object) path too.
    LitTiny curvature;curvature.replacement_value(9,true,{0.1f,0.2f,0.3f,1});auto cur=curvature.build();
    const auto cur_out=project_starfield_lit_material(cur,query,context());
    require(cur_out.evidence.dump().find("ignored_unconsumed_channels")!=std::string::npos&&
            cur_out.evidence.dump().find("\"texture_set_slot\":9")!=std::string::npos,
            "legacy slot9 ignore was not recorded");
}
void empty_controller_object_profile_and_strict_boundaries() {
    ObjectControllerTiny t;t.controller_event(100,0,true);auto file=t.build();
    const StarfieldLitMaterialRequest request{std::string(query),context()};
    auto results=project_starfield_object_lit_materials(file,std::span(&request,1));
    auto evidence=results[0].evidence;
    auto audit_value=evidence["base_safety_projection"]["controller_static_reference"];const auto audit=audit_value.dump();
    require(audit_value["profile"]==Json("empty-controller-static-v2")&&audit.find("380631a408c54f82bfbd70786c75e8bfa4945ecb")!=std::string::npos,"object v2 profile/reference commit missing");
    require(audit.find(file.source.sha256)!=std::string::npos&&audit.find("\"source_typed_body_bytes\":17")!=std::string::npos,"actual CDB provenance/17 typed bytes missing");
    require(audit.find("\"opaque_controller_body_bytes\":0")!=std::string::npos&&audit.find("qualified-empty-controller")!=std::string::npos,"typed Controller must not be an opaque skip");
    require(audit.find("not-evaluated")!=std::string::npos&&audit.find("not-applied-reference-handler-no-op")!=std::string::npos,"application boundary missing");
    require(results[0].bindings[0].logical_path=="textures/tests/diffuse.dds","profile must preserve actual DDS binding obligation");
    for(uint32_t owner:{101U,102U,103U,104U}) {
        ObjectControllerTiny dependency;dependency.controller_event(owner);auto projected=controller_project(dependency).evidence;
        require(projected["base_safety_projection"]["controller_static_reference"].dump().find("\"source_typed_body_bytes\":17")!=std::string::npos,"reachable dependency Controller lost source audit/application qualification");
    }
    for(auto strict:{0,1,2}) {
        try {
            if(strict==0)(void)inspect_starfield_material(file,query);
            else if(strict==1)(void)project_starfield_lit_material(file,query,context());
            else (void)project_starfield_base_map(file,query,context());
            throw std::runtime_error("strict consumer accepted qualified object-only Controller");
        } catch(const Error& error) {require(error.code()=="unsupported_selected_type","strict Controller guard changed");}
    }
    LitTiny free;auto free_file=free.build();
    auto controller_free=project_starfield_object_lit_materials(free_file,std::span(&request,1));
    require(controller_free[0].evidence.dump().find("controller_static_reference")==std::string::npos,"Controller-free success acquired empty audit fields");
    require(project_starfield_lit_material(free_file,query,context()).evidence.dump().find("controller_static_reference")==std::string::npos,"legacy success acquired profile fields");
}
void empty_controller_copy_audit_preserves_source() {
    ObjectControllerTiny t;insert_base(t,100,108,1);t.controller_event(108,0,true);
    auto out=controller_project(t);auto e=out.evidence;
    auto audit=e["base_safety_projection"]["controller_static_reference"];
    const auto source=audit["source_events"].dump(),resets=audit["copy_resets"].dump();
    require(source.find("qualified-empty-controller")!=std::string::npos&&source.find("upControllers")!=std::string::npos,"copy erased the original source Controller/schema");
    require(resets.find("reference-unapplied-controller-default")!=std::string::npos&&resets.find("copyBaseObject")!=std::string::npos,"fresh copy reset/source copy provenance missing");
    require(audit.dump().find("\"copy_reset_count\":1")!=std::string::npos,"single-copy reset count wrong");
    const auto effective=audit["effective_components"].dump();
    require(effective.find("reference-unapplied-controller-default; NOT wire/typed-consumed")!=std::string::npos,"default marker misreported as typed-consumed");
    require(e["base_safety_projection"]["structural_replay"].dump().find("reference-unapplied-controller-default; NOT wire/typed-consumed")!=std::string::npos,"ordinary structural audit misreported the fresh marker");
    require(audit.dump().find("allocator-field-values-not-observed")!=std::string::npos,"unknown allocator defaults must not become null/false values");
    ObjectControllerTiny multi;insert_base(multi,100,108,1);insert_base(multi,108,109,1);multi.controller_event(109,0,true);
    auto multiple=controller_project(multi).evidence;
    require(multiple["base_safety_projection"]["controller_static_reference"].dump().find("\"copy_reset_count\":2")!=std::string::npos,"each inheritance level needs a fresh reset");
    ObjectControllerTiny updated;insert_base(updated,100,108,1);updated.controller_event(108,0,true);updated.controller_event(100);
    auto current=controller_project(updated).evidence;
    auto current_audit=current["base_safety_projection"]["controller_static_reference"];
    require(current_audit.dump().find("\"source_event_count\":2")!=std::string::npos&&current_audit.dump().find("\"copy_reset_count\":1")!=std::string::npos,"later valid source event must not erase earlier typed/reset audit");
}
void empty_controller_profile_failures_and_batch_atomicity() {
    ObjectControllerTiny count;count.mapping_count=1;count.controller_event();controller_batch_rejects([&]{controller_project(count);});
    ObjectControllerTiny flag;flag.random_offset=1;flag.controller_event();controller_batch_rejects([&]{controller_project(flag);});
    ObjectControllerTiny slot;slot.controller_event(100,1);controller_batch_rejects([&]{controller_project(slot);});
    ObjectControllerTiny missing;missing.include_list=false;missing.controller_event();controller_batch_rejects([&]{controller_project(missing);});
    ObjectControllerTiny diff;diff.controller_event();diff.entries.back().diff=true;controller_batch_rejects([&]{controller_project(diff);},0,"unsupported_empty_controller_diff");
    ObjectControllerTiny user;user.controller_event();
    for(auto& [tag,body]:user.f.declarations)if(tag=="CLAS"&&body.size()>=12) {
        uint32_t ref=0;for(size_t i=0;i<4;++i)ref|=uint32_t(body[i])<<(8*i);
        if(ref==user.param)body[8]=4; // mutate the one declaration, not a duplicate CLAS
    }
    user.add(100,user.param,word(0,1));controller_batch_rejects([&]{controller_project(user);},0,"unsupported_selected_type");
    ObjectControllerTiny layer;layer.controller_event();layer.add(100,layer.layer,word(106),1);controller_batch_rejects([&]{controller_project(layer);},0,"unsupported_starfield_lit_material");
    // Owner ruling 2026-12-10: the decal component is admitted as an opaque projection and
    // recorded, so this batch must now project instead of refusing.
    ObjectControllerTiny decal;decal.controller_event();decal.add(100,decal.decal,word(1,1));
    const auto decal_out=controller_project(decal);
    require(decal_out.evidence.dump().find("\"decal_admitted_as_opaque\":true")!=std::string::npos,
            "admitted decal was not recorded");
    ObjectControllerTiny emission;emission.controller_event();emission.add(100,emission.emissive,word(1,1));controller_batch_rejects([&]{controller_project(emission);},0,"unsupported_starfield_lit_material");
    ObjectControllerTiny uv;uv.controller_event();uv.add(104,uv.channel,string("Two"));controller_batch_rejects([&]{controller_project(uv);},0,"unsupported_starfield_lit_material");
    directory_fixture::DirectoryFixture directory;directory.add();directory.missing_aux=true;auto directory_file=directory.build();
    const StarfieldLitMaterialRequest directory_request{std::string(query),context()};
    rejects([&]{project_starfield_object_lit_materials(directory_file,std::span(&directory_request,1));},"unsupported_directory_metadata");
    // Strict diagnostic inspection keeps its refusal, while the exporter still publishes a surface.
    {
        std::shared_ptr<Database> cache;
        auto out=detail::project_starfield_object_surface_materials_cached(directory_file,std::span(&directory_request,1),cache);
        const auto& fallback=std::get<StarfieldLitMaterial>(out.at(0));
        require(fallback.degradation_reason=="unsupported_directory_metadata"&&
                fallback.bindings[0].kind==LitBindingKind::authored_constant,
                "Directory semantics must be recorded, with a constant when there is no authored _color page");
    }
    {
        auto file=user.build();std::shared_ptr<Database> cache;
        auto out=detail::project_starfield_object_surface_materials_cached(file,std::span(&directory_request,1),cache);
        const auto& fallback=std::get<StarfieldLitMaterial>(out.at(0));
        require(fallback.degradation_reason=="unsupported_selected_type", "USER-only semantics must be explicitly degraded in export");
    }
    ObjectControllerTiny batch;batch.controller_event();constexpr auto alias="materials/tests/controller-second.mat";add_alias(batch,alias,200);auto file=batch.build();
    const std::vector<StarfieldLitMaterialRequest> good{{std::string(query),context()},{alias,context()}};
    require(project_starfield_object_lit_materials(file,good).size()==2,"qualified profile must support multiple material requests");
    auto bad=good;bad[1].context.uv1_count=0;bool returned=false;
    controller_batch_rejects([&]{auto partial=project_starfield_object_lit_materials(file,bad);(void)partial;returned=true;},1,"unsupported_starfield_lit_material");
    require(!returned,"later failure must not leak the earlier qualified Controller result");
    auto nif=good;nif[1].context.static_lighting_property=false;
    controller_batch_rejects([&]{project_starfield_object_lit_materials(file,nif);},1,"unsupported_starfield_lit_material");
    ObjectControllerTiny bad_second;bad_second.controller_event();add_alias(bad_second,alias,200);
    bad_second.random_offset=1;bad_second.controller_event(200);auto second_file=bad_second.build();returned=false;
    controller_batch_rejects([&]{auto partial=project_starfield_object_lit_materials(second_file,good);(void)partial;returned=true;},1);
    require(!returned,"unsupported second Controller must not leak the first qualified material");
}
void empty_diff_known_basis_and_v1_strict_boundaries() {
    ObjectControllerDiffTiny t;t.controller_event();t.empty_diff();auto file=t.build();
    Database db(file);auto ids=controller_root_closure(db);const auto events=db.events(ids);
    try {replay(db,ids,events,{},ReplayProfile::empty_controller_static_v1);throw std::runtime_error("v1 silently accepted Controller DIFF");}
    catch(const Error& error) {require(error.code()=="unsupported_empty_controller","v1 rejection semantics changed");}
    for(auto entry:{0,1,2}) {
        try {
            if(entry==0)(void)inspect_starfield_material(file,query);
            else if(entry==1)(void)project_starfield_lit_material(file,query,context());
            else (void)project_starfield_base_map(file,query,context());
            throw std::runtime_error("strict public entry accepted v2 Controller");
        } catch(const Error& error) {require(error.code()=="unsupported_selected_type","strict public Controller guard changed");}
    }
    auto object=diff_object_project(file);auto e=object[0].evidence;
    auto audit=e["base_safety_projection"]["controller_static_reference"];const auto text=audit.dump();
    require(audit["profile"]==Json("empty-controller-static-v2"),"object did not select v2");
    require(text.find("\"source_event_count\":2")!=std::string::npos&&text.find("\"source_typed_body_bytes\":23")!=std::string::npos,"mixed OBJT17/DIFF6 body/event counts wrong");
    require(text.find("\"source_token_count\":7")!=std::string::npos&&text.find("\"source_chunk_count\":3")!=std::string::npos,"mixed five/two token, two/one chunk counts wrong");
    require(text.find("\"objt_event_count\":1")!=std::string::npos&&text.find("\"empty_diff_event_count\":1")!=std::string::npos,"mixed event tag counts wrong");
    require(text.find("empty-diff-no-field-writes")!=std::string::npos&&text.find("\"field_write_count\":0")!=std::string::npos&&text.find("effective_basis")!=std::string::npos,"zero-write event and effective basis not separately audited");
    auto state=replay(db,ids,events,{},ReplayProfile::empty_controller_static_v2);
    Node objt,diff;size_t diff_count=0;
    for(const auto& event:state.events)if(event.event.name=="BSBind::ControllerComponent") {
        if(db.chunks.at(event.event.ordinal).tag=="OBJT")objt=event.value;
        else {diff=event.value;++diff_count;auto encoded=empty_controller_diff_event_json_v2(db,event);
            require(encoded["operation"]==Json("empty-diff-no-field-writes")&&encoded.dump().find("\"field_write_count\":0")!=std::string::npos,"dedicated DIFF serializer lost zero-write semantics");}
    }
    // Product semantic snapshots only; NOT a statement about native COW/pointers.
    require(objt&&diff&&diff_count==1&&objt==diff,"empty DIFF must retain the product basis snapshot");
    require(diff->origin&&objt->origin&&diff->origin->ordinal==objt->origin->ordinal&&diff->history.size()==1&&!diff->history.back().diff,"empty DIFF fabricated field origin/history");
}
void empty_diff_fresh_basis_and_late_source_snapshots() {
    ObjectControllerDiffTiny t;insert_base(t,100,108,1);t.controller_event(108,0,true);
    t.empty_diff(100,0xffff,0,true);t.empty_diff();
    // A later base OBJT and complete local OBJT must not mutate earlier events.
    t.controller_event(108);t.controller_event(100);auto file=t.build();
    auto objects=diff_object_project(file);auto evidence=objects[0].evidence;
    auto audit=evidence["base_safety_projection"]["controller_static_reference"];const auto text=audit.dump();
    require(text.find("\"source_event_count\":5")!=std::string::npos&&text.find("\"source_typed_body_bytes\":63")!=std::string::npos,"three OBJT17 plus two DIFF6 source count wrong");
    require(text.find("\"source_token_count\":19")!=std::string::npos&&text.find("\"source_chunk_count\":8")!=std::string::npos,"mixed repeated-DIFF physical counts wrong");
    require(text.find("\"copy_reset_count\":1")!=std::string::npos&&text.find("allocator-field-values-not-observed")!=std::string::npos,"fresh marker provenance/unknown boundary lost");
    Database db(file);auto ids=controller_root_closure(db);auto state=replay(db,ids,db.events(ids),{},ReplayProfile::empty_controller_static_v2);
    std::vector<Node> bases;std::vector<std::string> serialized;
    for(const auto& event:state.events)if(event.event.name=="BSBind::ControllerComponent"&&db.chunks.at(event.event.ordinal).tag=="DIFF") {
        bases.push_back(event.value);serialized.push_back(value_json(db,event.value).dump());
        require(event.value->kind=="reference-unapplied-controller-default"&&event.value->controller_default_reset&&!event.value->empty_controller,"fresh basis promoted to observed empty Controller");
        require(!event.value->origin&&event.value->history.empty()&&event.value->children.empty(),"empty DIFF fabricated wire origin/history/fields on fresh marker");
        auto row=empty_controller_diff_event_json_v2(db,event);const auto basis=row["effective_basis"].dump();
        require(basis.find("reference-unapplied-controller-default")!=std::string::npos&&basis.find("observed_controller")==std::string::npos,"DIFF serializer invented observed defaults");
    }
    require(bases.size()==2&&bases[0]==bases[1]&&serialized[0]==serialized[1],"repeated DIFF polluted prior unknown snapshot");
    const auto& final=state.states.at(100).components;auto current=std::find_if(final.begin(),final.end(),[](const Component& c){return c.name=="BSBind::ControllerComponent";});
    require(current!=final.end()&&current->value->kind=="qualified-empty-controller"&&current->value!=bases[0],"later complete OBJT must replace, not mutate, the earlier semantic basis");
    require(value_json(db,bases[0]).dump()==serialized[0],"later base/local update changed old DIFF basis history");
    ObjectControllerDiffTiny only_default;insert_base(only_default,100,108,1);only_default.controller_event(108,0,true);only_default.empty_diff(100,0xffff,0,true);
    auto default_objects=diff_object_project(only_default.build());auto default_evidence=default_objects[0].evidence;
    require(default_evidence["base_safety_projection"]["structural_replay"].dump().find("reference-unapplied-controller-default; NOT wire/typed-consumed")!=std::string::npos,"structural audit classified DIFF default basis as observed payload");
}
void empty_diff_rejection_history_and_batch_atomicity() {
    ObjectControllerDiffTiny missing;missing.empty_diff();auto missing_file=missing.build();
    controller_diff_batch_rejects([&]{diff_object_project(missing_file);});
    for(uint16_t sentinel:{uint16_t(0),uint16_t(0x8000),uint16_t(0xfffe)}) {
        ObjectControllerDiffTiny nonempty;nonempty.controller_event();nonempty.empty_diff(100,sentinel);nonempty.controller_event();auto file=nonempty.build();
        controller_diff_batch_rejects([&]{diff_object_project(file);}); // later valid OBJT cannot hide the invalid event
    }
    ObjectControllerDiffTiny aux;aux.controller_event();aux.empty_diff();aux.diff_aux=true;auto aux_file=aux.build();
    controller_diff_batch_rejects([&]{diff_object_project(aux_file);});
    ObjectControllerDiffTiny bad_prior;bad_prior.mapping_count=1;bad_prior.controller_event();bad_prior.empty_diff();auto prior_file=bad_prior.build();
    controller_diff_batch_rejects([&]{diff_object_project(prior_file);},0,"unsupported_empty_controller");
    ObjectControllerDiffTiny wrong_schema;wrong_schema.controller_event();wrong_schema.empty_diff();
    for(auto& [tag,body]:wrong_schema.f.declarations)if(tag=="CLAS"&&body.size()>=12) {
        uint32_t ref=0;for(size_t i=0;i<4;++i)ref|=uint32_t(body[i])<<(8*i);if(ref==wrong_schema.controller)body[4]=1;
    }
    auto schema_file=wrong_schema.build();controller_diff_batch_rejects([&]{diff_object_project(schema_file);},0,"unsupported_empty_controller");
    ObjectControllerDiffTiny relevant;relevant.empty_diff(104);auto relevant_file=relevant.build();
    controller_diff_batch_rejects([&]{diff_object_project(relevant_file);}); // UV Controller remains relevant, never opaque-skipped
    ObjectControllerDiffTiny batch;batch.controller_event();batch.empty_diff();constexpr auto alias="materials/tests/diff-second.mat";add_alias(batch,alias,200);
    batch.controller_event(200);batch.empty_diff(200);auto file=batch.build();
    const std::vector<StarfieldLitMaterialRequest> requests{{std::string(query),context()},{alias,context()}};
    auto good=project_starfield_object_lit_materials(file,requests);require(good.size()==2,"mixed zero-DIFF object batch failed");
    ObjectControllerDiffTiny bad;bad.controller_event();bad.empty_diff();add_alias(bad,alias,200);bad.empty_diff(200);auto bad_file=bad.build();
    require(diff_object_project(bad_file).size()==1,"valid first request must independently consume mixed source");bool returned=false;
    controller_diff_batch_rejects([&]{auto partial=project_starfield_object_lit_materials(bad_file,requests);(void)partial;returned=true;},1);
    require(!returned,"missing-basis second DIFF leaked partial material results");
}
}
int main() {try {modes_and_precision();constants_and_file_priority();constant_color_surface();inherited_nulls_and_order();curvature_and_strict_policy();glass_export_projection();batch_and_legacy();empty_controller_object_profile_and_strict_boundaries();empty_controller_copy_audit_preserves_source();empty_controller_profile_failures_and_batch_atomicity();empty_diff_known_basis_and_v1_strict_boundaries();empty_diff_fresh_basis_and_late_source_snapshots();empty_diff_rejection_history_and_batch_atomicity();std::cout<<"PASS "<<checks<<" object material controls\n";return 0;}catch(const std::exception& e){std::cerr<<"FAIL object material: "<<e.what()<<'\n';return 1;}}
