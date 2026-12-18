// Actual strict DDS/mip/RGTC implementation, no renderer or filesystem fixture.
#define main lit_dds_legacy_controls_main
#include "lit_dds_tests.cpp"
#undef main

int main() {
    try {
        auto bytes=fixture(bc4,5,5,3);
        for(size_t at=128;at<bytes.size();at+=8)block(bytes,at,128,192,all(0));
        auto f=std::make_shared<FileData>(file(bytes));
        for(auto purpose:{ScalarMaskPurpose::blender,ScalarMaskPurpose::global_detail,ScalarMaskPurpose::decal_opacity}) {
            const auto t=read_scalar_mask_dds(f,purpose);
            check(t.file.get()==f.get(),"mask must retain the actual immutable caller FileData");
            check(t.format==TextureFormat::Bc4Unorm&&!t.srgb_tagged&&t.mips.size()==3,"mask is linear BC4, all mips qualified");
            near(probe_scalar_mask_texel(t,purpose,0,4,4),128.0f/255);
            near(probe_scalar_mask_texel(t,purpose,2,0,0),128.0f/255);
            for(auto format:{bc5,bc1,bc3,dx10})rejects("unsupported_format",[&]{read_scalar_mask_dds(std::make_shared<FileData>(file(fixture(format))),purpose);});
            for(size_t n=0;n<bytes.size();++n) {auto bad=bytes;bad.resize(n);rejects("malformed_input",[&]{read_scalar_mask_dds(std::make_shared<FileData>(file(bad)),purpose);});}
            auto tail=bytes;tail.push_back(0);rejects("malformed_input",[&]{read_scalar_mask_dds(std::make_shared<FileData>(file(tail)),purpose);});
            rejects("invalid_arguments",[&]{probe_scalar_mask_texel(t,purpose,3,0,0);});
            rejects("invalid_arguments",[&]{probe_scalar_mask_texel(t,purpose,0,5,0);});
            auto forged=t;forged.mips[0].row_pitch++;
            rejects("malformed_input",[&]{probe_scalar_mask_texel(forged,purpose,0,0,0);});
        }
        rejects("invalid_arguments",[&]{read_scalar_mask_dds(f,ScalarMaskPurpose(3));});
        rejects("missing_asset",[&]{read_scalar_mask_dds({},ScalarMaskPurpose::blender);});
        check(lit_dds_legacy_controls_main()==0,"legacy DDS controls unchanged");
        std::cout<<"PASS "<<checks<<" scalar mask controls; CPU nearest is not GPU sampling\n";return 0;
    }catch(const std::exception& e){std::cerr<<"FAIL scalar mask: "<<e.what()<<'\n';return 1;}
}
