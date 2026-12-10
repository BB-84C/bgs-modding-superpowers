#include "internal.hpp"
#include <d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>

namespace bgs::scene::managed {
namespace {
using Microsoft::WRL::ComPtr;
struct SystemApi {
    HMODULE provider = nullptr, owner = nullptr;
    FARPROC address = nullptr;
    Json facts;
    SystemApi(const wchar_t* library, const char* symbol) {
        try {
            provider = LoadLibraryExW(library, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
            require(provider != nullptr, "device_api_error", "System32 graphics module load failed");
            address = GetProcAddress(provider, symbol);
            require(address != nullptr, "device_api_error", "Graphics export missing");
            require(GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, reinterpret_cast<LPCWSTR>(address), &owner) != FALSE,
                "device_api_error", "Resolved graphics API owner unavailable");
            wchar_t owner_name[32768]{}, provider_name[32768]{}, system[32768]{};
            const auto a = GetModuleFileNameW(owner, owner_name, 32768), b = GetModuleFileNameW(provider, provider_name, 32768);
            const auto c = GetSystemDirectoryW(system, 32768);
            require(a > 0 && a < 32768 && b > 0 && b < 32768 && c > 0 && c < 32768 && owner != GetModuleHandleW(nullptr),
                "device_api_error", "Invalid graphics API owner/provider path");
            const auto op = safe_path(fs::path(std::wstring(owner_name, a))), pp = safe_path(fs::path(std::wstring(provider_name, b)));
            const auto sp = safe_path(fs::path(std::wstring(system, c)));
            require(path_is_within(op, sp) && path_is_within(pp, sp), "device_api_error", "Graphics API owner/provider outside System32");
            facts = Json::Object{{"provider", wide_to_utf8(library)}, {"export", symbol},
                {"provider_module", file_pin(pp)}, {"resolved_module", file_pin(op)},
                {"resolved_address", static_cast<uint64_t>(reinterpret_cast<uintptr_t>(address))},
                {"actual_calls_use_GetProcAddress", true}, {"resolved_owner_is_helper", false}, {"signature_trust_claimed", false}};
        } catch (...) { release(); throw; }
    }
    SystemApi(const SystemApi&) = delete;
    SystemApi& operator=(const SystemApi&) = delete;
    ~SystemApi() { release(); }
    void release() noexcept { if (owner) FreeLibrary(owner); if (provider) FreeLibrary(provider); owner = provider = nullptr; }
};
struct Factory {
    SystemApi api{L"dxgi.dll", "CreateDXGIFactory1"};
    ComPtr<IDXGIFactory1> factory;
    Factory() {
        using Create = HRESULT(WINAPI*)(REFIID, void**);
        require(SUCCEEDED(reinterpret_cast<Create>(api.address)(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(factory.GetAddressOf()))),
            "device_api_error", "DXGI factory creation failed");
        require(GetProcAddress(api.provider, "CreateDXGIFactory1") == api.address, "device_api_error", "DXGI export changed");
    }
};
struct Adapter {
    UINT index{};
    DXGI_ADAPTER_DESC1 desc{};
    ComPtr<IDXGIAdapter1> handle;
};
struct Order {
    bool available = false;
    HRESULT status = S_OK;
    std::vector<Adapter> rows;
};
Order enumerate(Factory& f, const std::wstring& order) {
    Order result; ComPtr<IDXGIFactory6> newer;
    if (order == L"high_performance") {
        result.status = f.factory.As(&newer);
        if (FAILED(result.status)) return result;
    }
    result.available = true;
    for (UINT i = 0; i < 256; ++i) {
        Adapter row; row.index = i;
        const auto hr = order == L"high_performance"
            ? newer->EnumAdapterByGpuPreference(i, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&row.handle))
            : f.factory->EnumAdapters1(i, &row.handle);
        if (hr == DXGI_ERROR_NOT_FOUND) return result;
        require(SUCCEEDED(hr), "device_inventory_error", "Incomplete DXGI enumeration");
        require(SUCCEEDED(row.handle->GetDesc1(&row.desc)), "device_inventory_error", "Adapter descriptor unavailable");
        result.rows.push_back(std::move(row));
    }
    throw Error("resource_limit", "DXGI inventory exceeds 256; partial inventory is not selectable");
}
Json adapter_json(const Adapter& a) {
    const auto& d = a.desc;
    return Json::Object{{"index", a.index}, {"name", wide_to_utf8(d.Description)}, {"flags", d.Flags},
        {"software", (d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0}, {"remote", (d.Flags & DXGI_ADAPTER_FLAG_REMOTE) != 0},
        {"vendor_id", d.VendorId}, {"device_id", d.DeviceId}, {"subsystem_id", d.SubSysId}, {"revision", d.Revision},
        {"luid_high", static_cast<int32_t>(d.AdapterLuid.HighPart)}, {"luid_low", d.AdapterLuid.LowPart},
        {"dedicated_video_bytes", d.DedicatedVideoMemory}, {"shared_system_bytes", d.SharedSystemMemory}};
}
Json order_json(const Order& order) {
    Json rows = Json::array(); for (const auto& row : order.rows) rows.push_back(adapter_json(row));
    return Json::Object{{"available", order.available}, {"status_hresult", static_cast<uint32_t>(order.status)},
        {"complete", order.available}, {"adapters", rows}};
}
bool same_tuple(const DXGI_ADAPTER_DESC1& a, const DXGI_ADAPTER_DESC1& b) {
    return a.AdapterLuid.HighPart == b.AdapterLuid.HighPart && a.AdapterLuid.LowPart == b.AdapterLuid.LowPart &&
        a.VendorId == b.VendorId && a.DeviceId == b.DeviceId && a.SubSysId == b.SubSysId && a.Revision == b.Revision &&
        a.Flags == b.Flags && std::wstring_view(a.Description) == std::wstring_view(b.Description);
}
Adapter selected(Factory& f, const Request& r) {
    const auto preferred = enumerate(f, L"high_performance");
    if (!preferred.available)
        require(preferred.status == E_NOINTERFACE, "device_inventory_error", "Only missing Factory6 permits legacy order");
    const std::wstring order_name = preferred.available ? L"high_performance" : L"enum_adapters1";
    require(r.values.at(L"--adapter-order") == order_name, "device_mismatch", "Order differs from source-qualified Godot profile");
    const auto order = preferred.available ? preferred : enumerate(f, order_name);
    const auto index = word(r, L"--adapter-index");
    require(order.available && index < order.rows.size(), "device_mismatch", "Selected adapter index absent");
    const auto row = order.rows[index]; const auto& d = row.desc;
    require(d.AdapterLuid.HighPart == signed_word(r.values.at(L"--luid-high")) && d.AdapterLuid.LowPart == word(r, L"--luid-low") &&
        d.VendorId == word(r, L"--vendor-id") && d.DeviceId == word(r, L"--device-id") && d.SubSysId == word(r, L"--subsystem-id") &&
        d.Revision == word(r, L"--revision") && std::wstring_view(d.Description) == r.values.at(L"--expected-device-name"),
        "device_mismatch", "Fresh adapter tuple/index/name/LUID differs from caller selection");
    const bool hardware = r.values.at(L"--device-kind") == L"hardware";
    // The frozen argv has no flags parameter. Therefore accept only the exact
    // known flags for each declared kind, not arbitrary extra descriptor bits.
    require(d.Flags == (hardware ? 0u : static_cast<UINT>(DXGI_ADAPTER_FLAG_SOFTWARE)),
        "device_mismatch", "Unexpected software/remote/unknown adapter flags");
    if (hardware) {
        const auto matches = std::count_if(order.rows.begin(), order.rows.end(), [&](const Adapter& other) {
            const auto& x = other.desc;
            return x.Flags == 0 && x.VendorId == d.VendorId && x.DeviceId == d.DeviceId && x.SubSysId == d.SubSysId && x.Revision == d.Revision;
        });
        require(matches == 1, "ambiguous_device", "Duplicate physical tuple; no name/GPU0 guess");
    } else {
        require(std::count_if(order.rows.begin(), order.rows.end(), [](const Adapter& a) {
            return (a.desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0;
        }) == 1, "ambiguous_device", "Software regression adapter is not unique");
    }
    DXGI_ADAPTER_DESC1 current{};
    require(SUCCEEDED(row.handle->GetDesc1(&current)) && same_tuple(current, d), "device_mismatch", "Retained adapter descriptor drifted");
    return row;
}
}
Json device_inventory() {
    Factory f; Json orders = Json::object();
    for (const auto* name : {L"high_performance", L"enum_adapters1"}) orders[wide_to_utf8(name)] = order_json(enumerate(f, name));
    return Json::Object{{"DXGI_module", f.api.facts}, {"orders", orders}, {"GPU_device_created", false},
        {"Godot_started", false}, {"physical_BDF_UUID_PnP_authenticated", false}};
}
Json device_capability(const Request& r, bool& supported) {
    Factory f; const auto adapter = selected(f, r);
    SystemApi api(L"d3d12.dll", "D3D12CreateDevice"); ComPtr<ID3D12Device> device;
    using Create = HRESULT(WINAPI*)(IUnknown*, D3D_FEATURE_LEVEL, REFIID, void**);
    const auto hr = reinterpret_cast<Create>(api.address)(adapter.handle.Get(), D3D_FEATURE_LEVEL_12_0, IID_PPV_ARGS(&device));
    supported = SUCCEEDED(hr);
    Json formats = Json::array(); Json luid = nullptr;
    if (supported) {
        const auto actual = device->GetAdapterLuid();
        require(actual.HighPart == adapter.desc.AdapterLuid.HighPart && actual.LowPart == adapter.desc.AdapterLuid.LowPart,
            "device_mismatch", "Actual capability device LUID differs from retained adapter");
        luid = Json::Object{{"high", static_cast<int32_t>(actual.HighPart)}, {"low", actual.LowPart}};
        const UINT requested = word(r, L"--required-msaa"), count = requested ? requested : 1;
        const std::array<std::pair<DXGI_FORMAT, const char*>, 3> required{{
            {DXGI_FORMAT_R10G10B10A2_UNORM, "R10G10B10A2_UNORM"},
            {DXGI_FORMAT_D32_FLOAT_S8X24_UINT, "D32_FLOAT_S8X24_UINT"},
            {DXGI_FORMAT_R8G8B8A8_UNORM, "R8G8B8A8_UNORM"}}};
        for (const auto& [format, name] : required) {
            D3D12_FEATURE_DATA_MULTISAMPLE_QUALITY_LEVELS query{};
            query.Format = format; query.SampleCount = count; query.Flags = D3D12_MULTISAMPLE_QUALITY_LEVELS_FLAG_NONE;
            const auto status = device->CheckFeatureSupport(D3D12_FEATURE_MULTISAMPLE_QUALITY_LEVELS, &query, sizeof(query));
            const bool ok = SUCCEEDED(status) && query.NumQualityLevels > 0; supported = supported && ok;
            formats.push_back(Json::Object{{"format", name}, {"format_enum", static_cast<uint32_t>(format)},
                {"requested_msaa_samples", requested}, {"native_sample_count", count}, {"hresult", static_cast<uint32_t>(status)},
                {"num_quality_levels", query.NumQualityLevels}, {"supported", ok}});
        }
    }
    require(GetProcAddress(api.provider, "D3D12CreateDevice") == api.address, "device_api_error", "D3D12 export changed");
    device.Reset();
    return Json::Object{{"DXGI_module", f.api.facts}, {"D3D12_module", api.facts},
        {"selected_adapter", adapter_json(adapter)}, {"adapter_order", wide_to_utf8(r.values.at(L"--adapter-order"))},
        {"minimum_feature_level_requested", "12_0"}, {"create_hresult", static_cast<uint32_t>(hr)},
        {"device_created", SUCCEEDED(hr)}, {"probe_adapter_luid", luid}, {"formats", formats},
        {"all_requested_formats_supported", supported}, {"actual_child_luid_observed", nullptr},
        {"native_attachment_samples_observed", nullptr}, {"child_effective_samples_derived", nullptr},
        {"physical_BDF_UUID_PnP_authenticated", false}, {"fallback_attempted", false}};
}
} // namespace bgs::scene::managed
