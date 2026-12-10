#include "internal.hpp"
#include <algorithm>
#include <array>
#include <set>

namespace bgs::scene::managed {
void require(bool condition, const char* code, const char* message) {
    if (!condition) throw Error(code, message);
}
namespace {
bool equal(const fs::path& a, const fs::path& b) {
    return path_is_within(a, b) && path_is_within(b, a);
}
DWORD attributes(const fs::path& path) {
    const auto result = GetFileAttributesW(path.c_str());
    if (result == INVALID_FILE_ATTRIBUTES) {
        const auto error = GetLastError();
        require(error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND,
            "io_error", "Cannot inspect path metadata");
    }
    return result;
}
void protected_location(const fs::path& path) {
    // Deliberately conservative component guards. This is managed-local path
    // hygiene, not an ACL sandbox or a claim to discover every cloud sync root.
    static const std::set<std::string> denied{
        "windows", "program files", "program files (x86)", "programdata", "appdata",
        "steamapps", "stock game", "data", "savegame", "saves", "my games",
        "onedrive", "dropbox", "google drive", "my drive", "iclouddrive", ".git"};
    for (const auto& component : path.relative_path()) {
        const auto name = normalize_logical_path(path_to_utf8(component));
        require(!denied.contains(name) && !name.starts_with("onedrive - "),
            "protected_path", "System/game/save/cloud output path refused");
    }
    wchar_t windows[32768]{};
    const auto n = GetWindowsDirectoryW(windows, 32768);
    require(n > 0 && n < 32768, "io_error", "Windows directory unavailable");
    require(!path_is_within(path, fs::path(windows)), "protected_path", "Windows output refused");
    for (const auto* key : {L"OneDrive", L"OneDriveConsumer", L"OneDriveCommercial", L"Dropbox"}) {
        wchar_t value[32768]{};
        const auto count = GetEnvironmentVariableW(key, value, 32768);
        require(count < 32768, "resource_limit", "Protected root environment value too long");
        if (count) require(!path_is_within(path, fs::path(value)), "protected_path", "Configured cloud output refused");
    }
    for (auto p = path; p != p.root_path() && !p.empty(); p = p.parent_path()) {
        // An arbitrarily named installation still has a recognizable marker.
        for (const auto* marker : {L"Starfield.exe", L"SkyrimSE.exe", L"Fallout4.exe", L"CreationKit.exe",
                                  L"FalloutNV.exe", L"Fallout3.exe", L"Oblivion.exe"})
            require(attributes(p / marker) == INVALID_FILE_ATTRIBUTES, "protected_path", "Game installation output refused");
    }
}
void no_overlap(const fs::path& output, const fs::path& input) {
    require(!path_is_within(output, input) && !path_is_within(input, output),
        "protected_path", "Output overlaps declared input");
}
}
fs::path safe_path(const fs::path& input) {
    const auto& raw = input.native();
    require(input.is_absolute() && raw.size() < 32767 && raw.size() >= 3,
        "unsafe_path", "Absolute bounded local drive path required");
    require(input.root_name().native().size() == 2 && input.root_name().native()[1] == L':',
        "unsafe_path", "UNC and device namespaces refused");
    (void)normalize_logical_path(path_to_utf8(input.relative_path()));
    // Reject short-name aliases rather than let them bypass component protection.
    require(raw.find(L'~') == std::wstring::npos, "unsafe_path", "Short-name aliases refused");
    auto current = input.root_path();
    for (const auto& part : input.relative_path()) {
        current /= part;
        const auto attr = attributes(current);
        if (attr != INVALID_FILE_ATTRIBUTES)
            require(!(attr & FILE_ATTRIBUTE_REPARSE_POINT), "unsafe_path", "Reparse component refused");
    }
    return input.lexically_normal();
}
bool path_exists(const fs::path& path) { return attributes(path) != INVALID_FILE_ATTRIBUTES; }
void guard_root(const fs::path& input) {
    const auto root = safe_path(input);
    // A drive root and a first-level directory are not owned work roots.
    require(root.parent_path() != root.root_path() && root != root.root_path(),
        "unsafe_path", "Root/shallow owned directory refused");
    const auto attr = attributes(root);
    require(attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY),
        "unsafe_path", "Owned root must be an existing ordinary directory");
    protected_location(root);
}
void guard_output(const fs::path& input, const fs::path& root, bool parent_required) {
    guard_root(root);
    const auto path = safe_path(input);
    require(path_is_within(path, root) && !equal(path, root), "unsafe_path", "Output must be a strict owned-root descendant");
    // Home's standard AppData children are intentionally permitted; protect the
    // caller-selected top-level destinations in preflight, not those fixed leaves.
    require(!path_exists(path), "output_exists", "Output already exists; never replace or adopt");
    if (parent_required) {
        const auto attr = attributes(path.parent_path());
        require(attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY),
            "unsafe_path", "Output parent must already be an ordinary directory");
    }
}
void preflight(const Request& r) {
    guard_root(r.owned_root);
    guard_output(r.out, r.owned_root); protected_location(r.out);
    if (r.mode == Mode::run) {
        guard_output(r.home, r.owned_root); protected_location(r.home);
        no_overlap(safe_path(r.out), safe_path(r.home));
        const auto project = safe_path(r.project), exe = safe_path(r.godot), session = safe_path(r.session);
        require(path_exists(project) && fs::is_directory(project), "unsafe_path", "Staged project directory required");
        require(path_exists(safe_path(project / L"project.godot")) && path_exists(safe_path(project / L"scene_worker.gd")),
            "missing_input", "Staged worker/project missing");
        require(path_exists(exe) && path_exists(session), "missing_input", "Godot/startup input absent");
        for (const auto& input : {project, exe.parent_path(), session, self_executable()}) {
            no_overlap(safe_path(r.home), input); no_overlap(safe_path(r.out), input);
        }
    } else if (r.mode == Mode::environment_probe) {
        const auto home = safe_path(r.home);
        require(path_is_within(home, r.owned_root) && !equal(home, r.owned_root) && fs::is_directory(home),
            "unsafe_path", "Probe requires existing strict owned home");
        protected_location(home);
    }
}
void create_directory_new(const fs::path& path, const fs::path& root) {
    guard_output(path, root);
    require(CreateDirectoryW(path.c_str(), nullptr) != FALSE, "io_error", "Exclusive directory creation failed");
    (void)safe_path(path);
    require((attributes(path) & FILE_ATTRIBUTE_DIRECTORY) != 0, "io_error", "New directory readback failed");
}
void write_new(const fs::path& path, const fs::path& root, const Json& value) {
    guard_output(path, root);
    Handle file(CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
        FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    require(file.valid(), "io_error", "Exclusive receipt creation failed");
    const auto text = value.dump() + "\n"; DWORD done = 0;
    require(text.size() <= MAXDWORD && WriteFile(file.value, text.data(), static_cast<DWORD>(text.size()), &done, nullptr)
        && done == text.size() && FlushFileBuffers(file.value), "io_error", "Receipt write/flush failed");
}
LockedFile::LockedFile(const fs::path& input, uint64_t maximum) {
    const auto path = safe_path(input);
    handle = Handle(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
        FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
    require(handle.valid(), "io_error", "Cannot lock input against writers/deleters");
    BY_HANDLE_FILE_INFORMATION info{};
    require(GetFileInformationByHandle(handle.value, &info) != FALSE, "io_error", "Input handle metadata unavailable");
    require(!(info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)),
        "unsafe_path", "Input must be an ordinary file");
    wchar_t actual[32768]{};
    const auto n = GetFinalPathNameByHandleW(handle.value, actual, 32768, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    require(n > 4 && n < 32768 && std::wstring_view(actual, 4) == L"\\\\?\\",
        "unsafe_path", "Cannot resolve input handle path");
    const auto opened = safe_path(fs::path(std::wstring(actual + 4, n - 4)));
    require(equal(opened, path), "unsafe_path", "Opened input identity/path changed");
    const uint64_t size = (uint64_t(info.nFileSizeHigh) << 32) | info.nFileSizeLow;
    require(size <= maximum && size <= SIZE_MAX, "resource_limit", "Input exceeds byte budget");
    bytes.resize(static_cast<size_t>(size));
    for (size_t offset = 0; offset < bytes.size();) {
        const auto count = static_cast<DWORD>(std::min<size_t>(bytes.size() - offset, 16 * 1024 * 1024)); DWORD got = 0;
        require(ReadFile(handle.value, bytes.data() + offset, count, &got, nullptr) && got > 0,
            "io_error", "Locked input read failed"); offset += got;
    }
    descriptor = Json::Object{{"path", path_to_utf8(opened)}, {"bytes", size}, {"sha256", sha256(bytes)}};
}
void LockedFile::verify(uint64_t size, std::string_view hash) const {
    require(bytes.size() == size && sha256(bytes) == hash, "pin_mismatch", "Locked bytes do not match caller descriptor");
}
Json file_pin(const fs::path& path) { return LockedFile(path, 512ULL * 1024 * 1024).descriptor; }
Json process_identity(HANDLE process) {
    FILETIME creation{}, exit{}, kernel{}, user{};
    require(GetProcessTimes(process, &creation, &exit, &kernel, &user) != FALSE, "process_error", "GetProcessTimes failed");
    BOOL member = FALSE;
    require(IsProcessInJob(process, nullptr, &member) != FALSE, "job_error", "Job membership query failed");
    return Json::Object{{"pid", GetProcessId(process)},
        {"creation_time_filetime", (uint64_t(creation.dwHighDateTime) << 32) | creation.dwLowDateTime},
        {"member_of_job", member != FALSE}};
}
Json require_job() {
    BOOL member = FALSE;
    require(IsProcessInJob(GetCurrentProcess(), nullptr, &member) && member, "job_required", "Native run requires manager-owned Job membership");
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    require(QueryInformationJobObject(nullptr, JobObjectExtendedLimitInformation, &limits, sizeof(limits), nullptr) != FALSE,
        "job_error", "Cannot query inherited Job policy");
    require(!(limits.BasicLimitInformation.LimitFlags & (JOB_OBJECT_LIMIT_BREAKAWAY_OK | JOB_OBJECT_LIMIT_SILENT_BREAKAWAY_OK)),
        "job_error", "Breakaway-enabled Job refused");
    return Json::Object{{"identity", process_identity(GetCurrentProcess())},
        {"limit_flags", limits.BasicLimitInformation.LimitFlags}, {"creates_own_job", false},
        {"specific_job_assignment_authority", "external manager retains and verifies the actual Job"}};
}
std::wstring object_name(HANDLE object) {
    DWORD length = 0; GetUserObjectInformationW(object, UOI_NAME, nullptr, 0, &length);
    require(length > 0 && length < 65536, "desktop_error", "Object name size unavailable");
    std::vector<wchar_t> name(length / sizeof(wchar_t) + 1);
    require(GetUserObjectInformationW(object, UOI_NAME, name.data(), length, &length) != FALSE,
        "desktop_error", "Object name read failed"); return name.data();
}
std::wstring input_desktop_name() {
    const auto desktop = OpenInputDesktop(0, FALSE, DESKTOP_READOBJECTS);
    require(desktop != nullptr, "desktop_error", "Input desktop observation unavailable");
    std::wstring name;
    try { name = object_name(desktop); }
    catch (...) { CloseDesktop(desktop); throw; }
    require(CloseDesktop(desktop) != FALSE, "desktop_error", "Input desktop handle close failed");
    return name;
}
fs::path self_executable() {
    wchar_t name[32768]{}; const auto n = GetModuleFileNameW(nullptr, name, 32768);
    require(n > 0 && n < 32768, "io_error", "Self executable path unavailable");
    return safe_path(fs::path(std::wstring(name, n)));
}
Json receipt(const Request& r, bool ok, const Json& data, const Json& error) {
    return Json::Object{{"schema", "bgs-scene-managed-native/v1"}, {"tool", "bgs-scene-worker-native"},
        {"mode", wide_to_utf8(r.values.at(L"--mode"))}, {"ok", ok}, {"data", data}, {"error", error}};
}
} // namespace bgs::scene::managed
