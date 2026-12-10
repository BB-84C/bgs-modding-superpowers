#include "internal.hpp"
#include <shlobj.h>
#include <userenv.h>
#include <algorithm>

namespace bgs::scene::managed {
namespace {
using Values = std::map<std::wstring, std::wstring>;
Values environment_values(const fs::path& home, Json& sources) {
    wchar_t windows[32768]{};
    const auto count = GetWindowsDirectoryW(windows, 32768);
    require(count > 0 && count < 32768, "environment_error", "Actual Windows directory required");
    DWORD required = 0; SetLastError(ERROR_SUCCESS);
    const auto size_ok = GetAllUsersProfileDirectoryW(nullptr, &required);
    const auto size_error = GetLastError();
    require(!size_ok && required > 1 && required <= 32768, "environment_error", "All-users profile size query failed");
    std::vector<wchar_t> buffer(required, wchar_t(0xffff)); DWORD returned = required;
    require(GetAllUsersProfileDirectoryW(buffer.data(), &returned) && returned > 0 && returned <= required,
        "environment_error", "All-users profile query failed");
    const auto end = std::find(buffer.begin(), buffer.end(), L'\0');
    require(end != buffer.end() && end != buffer.begin(), "environment_error", "Unterminated all-users profile path");
    const auto all_users = safe_path(fs::path(std::wstring(buffer.begin(), end)));
    require(fs::is_directory(all_users), "environment_error", "All-users profile directory missing");
    const fs::path win(windows), profile = home / L"profile";
    sources = Json::Object{{"windows_directory_source", "GetWindowsDirectoryW"},
        {"all_users_profile_source", "GetAllUsersProfileDirectoryW"}, {"all_users_profile", path_to_utf8(all_users)},
        {"all_users_size_query_error", size_error}, {"parent_environment_copied", false}};
    return {{L"SystemRoot", win.native()}, {L"WINDIR", win.native()}, {L"SystemDrive", win.root_name().native()},
        {L"PATH", (win / L"System32").native()}, {L"APPDATA", (profile / L"AppData" / L"Roaming").native()},
        {L"LOCALAPPDATA", (profile / L"AppData" / L"Local").native()}, {L"TEMP", (home / L"tmp").native()},
        {L"TMP", (home / L"tmp").native()}, {L"TMPDIR", (home / L"tmp").native()},
        {L"USERPROFILE", profile.native()}, {L"HOME", profile.native()},
        {L"ProgramData", all_users.native()}, {L"ALLUSERSPROFILE", all_users.native()}};
}
Json value_json(const Values& values) {
    Json result = Json::object();
    for (const auto& [key, value] : values) result[wide_to_utf8(key)] = wide_to_utf8(value);
    return result;
}
Values actual_environment() {
    const auto block = GetEnvironmentStringsW();
    require(block != nullptr, "environment_error", "Cannot observe actual process environment");
    Values result;
    try {
        size_t consumed = 0;
        for (const wchar_t* p = block; *p;) {
            const size_t length = wcslen(p); consumed += length + 1;
            require(consumed < 32767, "environment_error", "Unexpected oversized process environment");
            const std::wstring entry(p, length); const auto split = entry.find(L'=');
            require(split != std::wstring::npos && split > 0 && result.emplace(entry.substr(0, split), entry.substr(split + 1)).second,
                "environment_error", "Unexpected hidden or duplicate environment entry");
            p += length + 1;
        }
    } catch (...) { FreeEnvironmentStringsW(block); throw; }
    require(FreeEnvironmentStringsW(block) != FALSE, "environment_error", "Environment observation cleanup failed");
    return result;
}
Json known_folder(REFKNOWNFOLDERID id, const fs::path& expected, bool require_owned) {
    PWSTR path = nullptr;
    const HRESULT status = SHGetKnownFolderPath(id, 0, nullptr, &path);
    const std::wstring observed = path ? path : L"";
    CoTaskMemFree(path);
    const bool equal = SUCCEEDED(status) && !observed.empty() &&
        path_is_within(fs::path(observed), expected) && path_is_within(expected, fs::path(observed));
    if (require_owned) {
        if (!equal) throw Error("environment_error", "flags=0 LocalAppData must resolve to exact owned standard profile Local",
            Json::Object{{"flags", 0}, {"hresult", static_cast<uint32_t>(status)},
                {"observed", wide_to_utf8(observed)}, {"expected", path_to_utf8(expected)}});
        require(fs::is_directory(safe_path(fs::path(observed))), "environment_error", "Observed LocalAppData directory unavailable");
    }
    return Json::Object{{"flags", 0}, {"hresult", static_cast<uint32_t>(status)},
        {"path", wide_to_utf8(observed)}, {"expected_owned_path", path_to_utf8(expected)},
        {"matches_owned_standard_path", equal}, {"required_owned", require_owned},
        {"shared_path_accepted", !require_owned && SUCCEEDED(status) && !equal},
        {"scope", require_owned ? "actual child process flags=0 query" : "observation only; shared LocalLow is an accepted boundary, not cache isolation"}};
}
}
Environment make_environment(const Request& r) {
    Json sources; const auto values = environment_values(r.home, sources);
    const auto profile = r.home / L"profile", appdata = profile / L"AppData";
    Json directories = Json::array();
    for (const auto& path : {profile, appdata, appdata / L"Local", appdata / L"LocalLow", appdata / L"Roaming", r.home / L"tmp"}) {
        create_directory_new(path, r.owned_root);
        directories.push_back(Json::Object{{"path", path_to_utf8(path)}, {"created_new", true}, {"ordinary_directory", true}});
    }
    std::vector<std::pair<std::wstring, std::wstring>> sorted(values.begin(), values.end());
    std::sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) { return _wcsicmp(a.first.c_str(), b.first.c_str()) < 0; });
    Environment result;
    for (const auto& [key, value] : sorted) {
        const auto entry = key + L"=" + value;
        result.block.insert(result.block.end(), entry.begin(), entry.end()); result.block.push_back(0);
    }
    result.block.push_back(0);
    require(result.block.size() <= 32767, "resource_limit", "Constructed environment exceeds UTF-16 budget");
    result.facts = Json::Object{{"explicit_child_environment", value_json(values)}, {"variable_count", values.size()},
        {"sources", sources}, {"directories", directories}, {"parent_environment_modified", false},
        {"registry_modified", false}, {"OS_driver_shared_cache_isolated", false}, {"GPU_isolated_by_desktop", false}};
    return result;
}
Json environment_probe(const Request& r) {
    Json sources; const auto expected = environment_values(r.home, sources), observed = actual_environment();
    require(observed == expected && observed.size() == 13, "environment_error", "Probe is not running in the exact constructed 13-variable environment");
    const auto appdata = r.home / L"profile" / L"AppData";
    for (const auto& dir : {appdata / L"Local", appdata / L"LocalLow", appdata / L"Roaming", r.home / L"tmp"})
        require(fs::is_directory(safe_path(dir)), "environment_error", "Required standard owned directory absent");
    return Json::Object{{"actual_environment", value_json(observed)}, {"variable_count", observed.size()},
        {"local_app_data", known_folder(FOLDERID_LocalAppData, appdata / L"Local", true)},
        {"local_app_data_low", known_folder(FOLDERID_LocalAppDataLow, appdata / L"LocalLow", false)},
        {"identity", process_identity(GetCurrentProcess())}, {"DXGI_requested_by_probe", false},
        {"registry_modified", false}, {"OS_driver_shared_cache_isolated", false}};
}
} // namespace bgs::scene::managed
