#include "allocation_probe.hpp"
#include <atomic>
#include <cstdlib>
#include <new>

// Kept in a separate non-LTCG translation unit, with noinline entry points and
// atomic observable state. The actual product/test vector copies retain /O2.
// No std::vector, streams or JSON calls are made while recording an allocation.
namespace {
std::atomic<bool> recording{};
std::atomic<size_t> cursor{};
std::array<allocation_probe::Request,512> requests;
std::atomic<uintptr_t> escaped_storage{};
std::atomic<float> escaped_value{};
__declspec(noinline) void record(void* address,size_t bytes) noexcept {
    if (!recording.load()) return;
    const auto slot=cursor.fetch_add(1);
    if (slot<requests.size()) requests[slot]={bytes,reinterpret_cast<uintptr_t>(address)};
}
}
__declspec(noinline) void* operator new(std::size_t n) {
    if (void* p=std::malloc(n ? n : 1)) { record(p,n); return p; }
    throw std::bad_alloc();
}
__declspec(noinline) void* operator new[](std::size_t n) { return ::operator new(n); }
__declspec(noinline) void operator delete(void* p) noexcept { std::free(p); }
__declspec(noinline) void operator delete[](void* p) noexcept { std::free(p); }
__declspec(noinline) void operator delete(void* p,std::size_t) noexcept { std::free(p); }
__declspec(noinline) void operator delete[](void* p,std::size_t) noexcept { std::free(p); }

namespace allocation_probe {
__declspec(noinline) void begin() noexcept {
    recording.store(false); cursor.store(0); recording.store(true);
}
__declspec(noinline) Capture end() noexcept {
    recording.store(false);
    Capture result;
    const auto n=cursor.load();
    result.overflow=n>result.requests.size();
    result.count=result.overflow ? result.requests.size() : n;
    for (size_t i=0;i<result.count;++i) result.requests[i]=requests[i];
    return result;
}
__declspec(noinline) void escape_vertices(const bgs::scene::Vertex* values,size_t n) noexcept {
    escaped_storage.store(reinterpret_cast<uintptr_t>(values));
    // A separate-TU observer can inspect the contents, not merely an unused
    // pointer. This also keeps the private premature-copy counterfactual real.
    float sum=0;
    for (size_t i=0;i<n;++i) sum+=values[i].position.x+values[i].uv.y;
    escaped_value.store(sum);
}
__declspec(noinline) std::vector<bgs::scene::Vertex> reference_copy(
    const std::vector<bgs::scene::Vertex>& source) {
    auto result=source;
    escape_vertices(result.data(),result.size());
    return result;
}
} // namespace allocation_probe
