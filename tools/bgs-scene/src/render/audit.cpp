#include "internal.hpp"
#include <Psapi.h>
#include <algorithm>
#include <cwctype>
#include <fstream>

namespace bgs::scene::render_detail {
namespace {
struct Windows { uint32_t count{}, visible{}; };
BOOL CALLBACK own_window(HWND window, LPARAM data) {
    DWORD owner{};
    GetWindowThreadProcessId(window, &owner);
    if (owner == GetCurrentProcessId()) {
        auto& counts = *reinterpret_cast<Windows*>(data);
        ++counts.count; if (IsWindowVisible(window)) ++counts.visible;
    }
    return TRUE; // Never read another process's title, text, or accessibility data.
}
std::wstring module_path(HMODULE module) {
    std::wstring buffer(32768, L'\0');
    auto size = GetModuleFileNameExW(GetCurrentProcess(), module, buffer.data(), static_cast<DWORD>(buffer.size()));
    if (!size || size >= buffer.size()) check(HRESULT_FROM_WIN32(size ? ERROR_INSUFFICIENT_BUFFER : GetLastError()), "GetModuleFileNameExW(self)");
    buffer.resize(size); return buffer;
}
}
Json audit_process() {
    Json modules = Json::array(), forbidden = Json::array();
    DWORD bytes{};
    std::vector<HMODULE> handles(256);
    for (;;) {
        if (!EnumProcessModulesEx(GetCurrentProcess(), handles.data(), static_cast<DWORD>(handles.size()*sizeof(HMODULE)), &bytes, LIST_MODULES_ALL))
            check(HRESULT_FROM_WIN32(GetLastError()), "EnumProcessModulesEx(self)");
        if (bytes <= handles.size()*sizeof(HMODULE)) break;
        if (bytes > 4096*sizeof(HMODULE)) throw Error("resource_limit", "Own module inventory exceeds 4096 entries");
        handles.resize(bytes/sizeof(HMODULE)+16);
    }
    handles.resize(bytes/sizeof(HMODULE));
    bool warp = false;
    const auto image = std::filesystem::path(module_path(nullptr));
    for (auto handle : handles) {
        auto path = std::filesystem::path(module_path(handle));
        auto name = path.filename().wstring();
        std::transform(name.begin(),name.end(),name.begin(),[](wchar_t c){return static_cast<wchar_t>(std::towlower(c));});
        warp |= name == L"d3d10warp.dll";
        // The executing test/CLI image is legitimate. Flag application DLLs,
        // not generic system APIs or an executable's own path spelling.
        bool bad = path.extension()==L".dll" && (name.starts_with(L"qt") || name.starts_with(L"nvngx") ||
            name.starts_with(L"nvapi") || name==L"creationkit.dll" || name==L"starfield.dll" ||
            name==L"fallout4.dll" || name==L"skyrimse.dll");
        if (bad) forbidden.push_back(path_to_utf8(path));
        modules.push_back(Json::Object{{"path",path_to_utf8(path)},{"basename",wide_to_utf8(name)}});
    }
    Windows windows;
    if (!EnumWindows(own_window,reinterpret_cast<LPARAM>(&windows)))
        check(HRESULT_FROM_WIN32(GetLastError()), "EnumWindows(own PID only)");
    std::ifstream input(image, std::ios::binary | std::ios::ate);
    if (!input) throw Error("io_error", "Cannot read own executable identity");
    auto size=input.tellg();
    if (size<0 || static_cast<uint64_t>(size)>512ULL*1024*1024) throw Error("resource_limit", "Own executable identity size exceeds budget");
    std::vector<uint8_t> executable(static_cast<size_t>(size)); input.seekg(0);
    input.read(reinterpret_cast<char*>(executable.data()),static_cast<std::streamsize>(executable.size()));
    if (!input) throw Error("io_error", "Cannot finish reading own executable identity");
    return Json::Object{{"pid",GetCurrentProcessId()}, {"image",path_to_utf8(image)},
        {"image_sha256",sha256(executable)}, {"image_bytes",executable.size()},
        {"self_modules",std::move(modules)}, {"module_inventory_scope","current process at post-readback time"},
        {"warp_module_loaded",warp}, {"forbidden_application_modules",std::move(forbidden)},
        {"own_top_level_windows",Json::Object{{"count",windows.count},{"visible_count",windows.visible},
            {"scope","EnumWindows filtered by GetCurrentProcessId; no titles read"}}},
        {"no_window_creation_apis_used",true},
        {"window_api_policy","no HWND creation, swapchain, desktop input or message pump; EnumWindows is observation only"}};
}
} // namespace bgs::scene::render_detail
