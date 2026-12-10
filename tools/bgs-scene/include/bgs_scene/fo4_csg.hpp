#pragma once
#include "bgs_scene/core.hpp"
#include <iosfwd>

namespace bgs::scene {
inline constexpr uint32_t fo4_csg_block_bytes = 65536;
inline constexpr uint32_t fo4_csg_max_range = 1024 * 1024;

struct Fo4CsgBlockProof {
    uint32_t index{}, packed_bytes{}, inflated_bytes{};
    uint64_t file_offset{}, psg_offset{};
    std::string packed_sha256, inflated_sha256;
};
struct Fo4CsgRange {
    uint64_t file_bytes{}, psg_offset{}, directory_bytes_read{}, object_directory_bytes_skipped{};
    uint64_t packed_bytes_read{}, inflated_bytes{};
    uint32_t filename_hash{}, object_count{}, chunk_count{};
    std::string directory_sha256;
    std::vector<Fo4CsgBlockProof> blocks;
    std::vector<uint8_t> bytes;
};
// Caller owns a seekable read-only stream. basename is its ASCII filename, not a path.
Fo4CsgRange read_fo4_csg_range(std::istream&, std::string_view basename, uint32_t expected_hash,
                               uint64_t psg_offset, uint64_t length);
}
