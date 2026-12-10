#pragma once
#include "bgs_scene/render.hpp"
#include <Windows.h>
#include <wrl/client.h>
#include <string_view>

namespace bgs::scene::render_detail {
using Microsoft::WRL::ComPtr;
inline void check(HRESULT hr, std::string_view operation) {
    if (FAILED(hr)) throw Error("renderer_error", "Windows graphics/codec operation failed",
        Json::Object{{"operation", operation}, {"hresult", static_cast<uint32_t>(hr)}});
}
class ErrorMode {
public:
    ErrorMode() {
        if (!SetThreadErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX, &old_))
            check(HRESULT_FROM_WIN32(GetLastError()), "SetThreadErrorMode");
    }
    ~ErrorMode() { SetThreadErrorMode(old_, nullptr); }
    ErrorMode(const ErrorMode&) = delete;
    ErrorMode& operator=(const ErrorMode&) = delete;
private:
    DWORD old_{};
};
class ComApartment {
public:
    ComApartment() : hr_(CoInitializeEx(nullptr, COINIT_MULTITHREADED)) {
        // WIC may also be called from a host's existing STA. Do not change it.
        if (hr_ != RPC_E_CHANGED_MODE) check(hr_, "CoInitializeEx");
    }
    ~ComApartment() { if (SUCCEEDED(hr_)) CoUninitialize(); }
private:
    HRESULT hr_;
};
Json audit_process();
inline size_t rgba_size(uint32_t width, uint32_t height) {
    if (!width || !height) throw Error("invalid_arguments", "Frame dimensions must be positive");
    if (width > 4096 || height > 4096)
        throw Error("resource_limit", "Frame budget is at most 4096 by 4096 pixels");
    return checked_multiply(checked_multiply(width, height, "pixels"), 4, "rgba8");
}
inline Json matrix_json(const Mat4& matrix) {
    Json result = Json::array(); for (float value : matrix.m) result.push_back(value); return result;
}
inline Json vec_json(Vec3 v) { return Json::Array{v.x,v.y,v.z}; }
} // namespace bgs::scene::render_detail
