#include "bgs_scene/lit_asset.hpp"

namespace bgs::scene {
// Test-only typed base serializer. CMake renames the assembler's base JSON seam
// to this symbol to avoid pulling an asset-loader/DDS implementation into a test
// that supplies its own DDS/mesh/material doubles. The actual lit serializer is
// still exercised. Real base JSON parity is a separate CLI/integration check.
Json lit_assembly_base_json_double(const LoadedAsset& asset) {
    return Json::Object{{"typed_base_serializer_double",true},{"game",asset.game},
        {"surface_count",asset.surfaces.size()},{"required_file_count",asset.required_files.size()}};
}
// Isolated assembler targets use token files, not DDS wire data. Real scalar
// format/mip/CPU probes live in scalar_mask_tests and link the actual decoder.
DdsTexture read_scalar_mask_dds(std::shared_ptr<const FileData> file,ScalarMaskPurpose purpose) {
    if(purpose!=ScalarMaskPurpose::blender&&purpose!=ScalarMaskPurpose::global_detail)
        throw Error("invalid_arguments","Unknown typed-double scalar purpose");
    if(!file)throw Error("missing_asset","Missing typed-double scalar bytes");
    if(file->bytes.at(0)!=2)throw Error("unsupported_format","Typed scalar fixture is not BC4");
    DdsTexture t;t.file=std::move(file);t.width=t.height=4;t.format=TextureFormat::Bc4Unorm;
    t.mips={{4,4,8,0,1}};return t;
}
} // namespace bgs::scene
