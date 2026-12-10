#pragma once
#include "bgs_scene/asset.hpp"
#include <array>
#include <cstddef>
#include <cstdint>

// Test-only replacement-allocation instrumentation. Raw requests are recorded
// without allocating. Calibrate against the actual std::vector<Vertex> copy;
// its operator-new request can include implementation-specific alignment space.
namespace allocation_probe {
struct Request { size_t bytes{}; uintptr_t base{}; };
struct Capture {
    std::array<Request,512> requests{};
    size_t count{};
    bool overflow{};
};
void begin() noexcept;
Capture end() noexcept;
std::vector<bgs::scene::Vertex> reference_copy(const std::vector<bgs::scene::Vertex>&);
void escape_vertices(const bgs::scene::Vertex*,size_t) noexcept;
} // namespace allocation_probe
