#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace bgs::scene::managed {
// UpdateProcThreadAttribute retains lpValue until DeleteProcThreadAttributeList.
// This owner must not move after registering data(). The HANDLE values themselves
// are still owned by the caller's three stdio RAII objects.
template<class HandleValue>
class StdioHandleList {
public:
    StdioHandleList(HandleValue in, HandleValue out, HandleValue err) : values_{in, out, err} {}
    StdioHandleList(const StdioHandleList&) = delete;
    StdioHandleList& operator=(const StdioHandleList&) = delete;
    StdioHandleList(StdioHandleList&&) = delete;
    StdioHandleList& operator=(StdioHandleList&&) = delete;
    HandleValue* data() noexcept { return values_.data(); }
    constexpr std::size_t byte_size() const noexcept { return values_.size() * sizeof(HandleValue); }
private:
    std::array<HandleValue, 3> values_;
};

struct CreationResult { bool created; uint32_t error; };
// No formatting, allocation, logging or other OS call between a failed create
// and reading its thread-local last error. The pure seam is mockable offline.
template<class Create, class ReadLastError>
CreationResult capture_creation(Create&& create, ReadLastError&& last_error) {
    if (std::forward<Create>(create)()) return {true, 0};
    return {false, static_cast<uint32_t>(std::forward<ReadLastError>(last_error)())};
}
} // namespace bgs::scene::managed
