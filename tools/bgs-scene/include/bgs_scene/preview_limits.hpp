#pragma once
#include <cstddef>
#include <cstdint>

namespace bgs::scene {
// Existing backend admission budgets, shared by pre-expansion composition.
inline constexpr uint64_t preview_upload_budget = 512ULL * 1024 * 1024;
inline constexpr size_t preview_surface_budget = 4096;
// Draw capacity a whole-CELL roster may ask for; the preview surfaces keep their
// own smaller budget above.
inline constexpr size_t draw_capacity_budget = 65536;
// Deliberately bounded controlled-preview mode, not an engine instance limit.
// A whole CELL arrives as one roster: an interior can place hundreds of distinct
// NIFs thousands of times. The structural guard stays for the single-object
// preview surfaces, while the scene package is bounded by its own geometry and
// texture budgets (ScenePackageLimits), which is where a real cell is limited.
inline constexpr size_t controlled_instance_budget = 4096;
inline constexpr size_t instance_id_max_utf8_bytes = 256;
} // namespace bgs::scene
