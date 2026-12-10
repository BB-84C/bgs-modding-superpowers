#pragma once
#include <cstddef>
#include <cstdint>

namespace bgs::scene {
// Existing backend admission budgets, shared by pre-expansion composition.
inline constexpr uint64_t preview_upload_budget = 512ULL * 1024 * 1024;
inline constexpr size_t preview_surface_budget = 4096;
// Deliberately bounded controlled-preview mode, not an engine instance limit.
inline constexpr size_t controlled_instance_budget = 64;
inline constexpr size_t instance_id_max_utf8_bytes = 256;
} // namespace bgs::scene
