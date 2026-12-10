// Actual wire reader, in-memory bytes. Old reader controls remain independent.
#define main shading_legacy_controls_main
#include "shading_mesh_tests.cpp"
#undef main

int main() {
    try {
        Spec spec;spec.uv2_count=3;spec.color_count=3;auto f=wire(spec);
        const size_t colors=4+4+spec.indices.size()*2+4+4+4+18+4+12+4+12+4;
        for(size_t i=0;i<3;++i) {
            f.bytes.at(colors+4*i)=17;f.bytes.at(colors+4*i+1)=83;
            f.bytes.at(colors+4*i+2)=201;f.bytes.at(colors+4*i+3)=127;
        }
        f.source.sha256=sha256(f.bytes);const auto before=f.bytes;
        const auto old=read_starfield_shading_mesh(f);auto surface=read_starfield_surface_mesh(f);
        check(surface.mesh.metadata==old.mesh.metadata,"surface projection must preserve every legacy raw array/section");
        check(old.surface_streams.rgba8.empty()&&old.surface_streams.uv2.empty(),"old reader must not allocate new output streams");
        check(surface.surface_streams.rgba8.size()==3&&surface.surface_streams.uv2.size()==3,"source counts must own arrays");
        for(size_t i=0;i<3;++i) {
            check(surface.surface_streams.rgba8[i]==std::array<uint8_t,4>{201,83,17,127},"BGRA must reorder every unequal channel");
            check(surface.surface_streams.uv2[i].x==0&&surface.surface_streams.uv2[i].x!=surface.mesh.vertices[i].uv.x,"UV2 must use its own wire span, not copy UV1");
        }
        check(f.bytes==before,"surface reader must not mutate input bytes");
        f.bytes.clear();check(surface.surface_streams.rgba8[0][0]==201,"owned streams survive source destruction");
        Spec partial;partial.uv2_count=2;partial.color_count=1;
        const auto p=read_starfield_surface_mesh(wire(partial));
        check(p.surface_streams.uv2.size()==2&&p.surface_streams.rgba8.size()==1,"reader preserves partial source; consumer qualifies it");
        const auto complete=wire(spec);
        for(size_t n=0;n<complete.bytes.size();++n) {auto bad=complete;bad.bytes.resize(n);rejects("malformed_input",[&]{read_starfield_surface_mesh(bad);});}
        auto tail=complete;tail.bytes.push_back(0);rejects("malformed_input",[&]{read_starfield_surface_mesh(tail);});
        auto nonfinite=complete;const size_t uv2_start=4+4+spec.indices.size()*2+4+4+4+18+4+12+4;
        nonfinite.bytes.at(uv2_start)=0;nonfinite.bytes.at(uv2_start+1)=0x7c;
        rejects("malformed_input",[&]{read_starfield_surface_mesh(nonfinite);});
        check(shading_legacy_controls_main()==0,"legacy mesh controls must remain intact");
        std::cout<<"PASS "<<checks<<" surface stream wire controls\n";return 0;
    }catch(const std::exception& e){std::cerr<<"FAIL surface streams: "<<e.what()<<'\n';return 1;}
}
