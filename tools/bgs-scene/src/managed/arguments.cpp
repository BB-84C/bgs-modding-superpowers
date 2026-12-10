#include "internal.hpp"
#include <limits>
#include <set>

namespace bgs::scene::managed {
uint64_t unsigned_decimal(std::wstring_view text, uint64_t maximum) {
    require(!text.empty(), "invalid_arguments", "Empty decimal integer");
    uint64_t result = 0;
    for (const wchar_t c : text) {
        require(c >= L'0' && c <= L'9', "invalid_arguments", "Exact decimal digits required");
        const auto digit = static_cast<uint64_t>(c - L'0');
        require(digit <= maximum && result <= (maximum - digit) / 10,
            "invalid_arguments", "Integer exceeds declared range");
        result = result * 10 + digit;
    }
    return result;
}
int32_t signed_word(std::wstring_view text) {
    const bool negative = !text.empty() && text.front() == L'-';
    if (negative) text.remove_prefix(1);
    const auto n = unsigned_decimal(text, negative ? uint64_t(INT32_MAX) + 1 : INT32_MAX);
    return static_cast<int32_t>(negative ? -static_cast<int64_t>(n) : static_cast<int64_t>(n));
}
uint32_t word(const Request& r, const wchar_t* key) {
    return static_cast<uint32_t>(unsigned_decimal(r.values.at(key), UINT32_MAX));
}
Request parse_arguments(const std::vector<std::wstring>& args) {
    require(args.size() % 2 == 0, "invalid_arguments", "Explicit option/value pairs required");
    Request r;
    for (size_t i = 0; i < args.size(); i += 2) {
        require(!args[i + 1].empty(), "invalid_arguments", "Empty option value");
        // Validate UTF-16 before it can reach Win32 or JSON output.
        (void)wide_to_utf8(args[i]); (void)wide_to_utf8(args[i + 1]);
        require(args[i + 1].find(L'\0') == std::wstring::npos,
            "invalid_arguments", "Embedded NUL in argument");
        require(r.values.emplace(args[i], args[i + 1]).second,
            "invalid_arguments", "Duplicate option");
    }
    require(r.values.contains(L"--mode"), "invalid_arguments", "Missing --mode");
    const auto& mode = r.values.at(L"--mode");
    if (mode == L"inventory") r.mode = Mode::inventory;
    else if (mode == L"capability") r.mode = Mode::capability;
    else if (mode == L"run") r.mode = Mode::run;
    else if (mode == L"environment-probe") r.mode = Mode::environment_probe;
    else throw Error("invalid_arguments", "Unknown mode");
    std::set<std::wstring> keys{L"--mode", L"--owned-root", L"--out"};
    if (r.mode == Mode::capability || r.mode == Mode::run) {
        for (const auto* key : {L"--device-kind", L"--expected-device-name", L"--required-msaa",
             L"--adapter-order", L"--adapter-index", L"--luid-high", L"--luid-low", L"--vendor-id",
             L"--device-id", L"--subsystem-id", L"--revision"}) keys.insert(key);
    }
    if (r.mode == Mode::environment_probe || r.mode == Mode::run) keys.insert(L"--home");
    if (r.mode == Mode::run) {
        for (const auto* key : {L"--godot", L"--godot-bytes", L"--godot-sha256", L"--godot-profile",
             L"--project", L"--session", L"--session-bytes", L"--session-sha256"}) keys.insert(key);
    }
    require(keys.size() == r.values.size(), "invalid_arguments", "Missing or unknown mode option");
    for (const auto& key : keys)
        require(r.values.contains(key), "invalid_arguments", "Missing or unknown mode option");
    r.owned_root = r.values.at(L"--owned-root"); r.out = r.values.at(L"--out");
    if (r.values.contains(L"--home")) r.home = r.values.at(L"--home");
    if (r.mode == Mode::capability || r.mode == Mode::run) {
        const auto& kind = r.values.at(L"--device-kind");
        require(kind == L"hardware" || kind == L"software-regression", "invalid_arguments", "Unknown device kind");
        const auto& order = r.values.at(L"--adapter-order");
        require(order == L"high_performance" || order == L"enum_adapters1", "invalid_arguments", "Unknown adapter order");
        (void)signed_word(r.values.at(L"--luid-high"));
        for (const auto* key : {L"--adapter-index", L"--luid-low", L"--vendor-id", L"--device-id", L"--subsystem-id", L"--revision"})
            (void)word(r, key);
        const auto samples = word(r, L"--required-msaa");
        require(samples == 0 || samples == 1 || samples == 2 || samples == 4 || samples == 8,
            "invalid_arguments", "MSAA must be 0, 1, 2, 4 or 8");
    }
    if (r.mode == Mode::run) {
        r.godot = r.values.at(L"--godot"); r.project = r.values.at(L"--project"); r.session = r.values.at(L"--session");
        require(unsigned_decimal(r.values.at(L"--godot-bytes"), 512ULL * 1024 * 1024) > 0,
            "invalid_arguments", "Positive bounded Godot size required");
        require(unsigned_decimal(r.values.at(L"--session-bytes"), 65536) > 0,
            "invalid_arguments", "Positive bounded startup size required");
        for (const auto* key : {L"--godot-sha256", L"--session-sha256"}) {
            const auto& hash = r.values.at(key);
            require(hash.size() == 64 && hash.find_first_not_of(L"0123456789abcdef") == std::wstring::npos,
                "invalid_arguments", "Lowercase SHA-256 required");
        }
        // A profile is a semantic adapter-order contract, not a native trust
        // database. The caller's source-bound registry owns approved byte pins.
        require(r.values.at(L"--godot-profile") == L"godot-4.7.2-win64-d3d12/v1",
            "unsupported_profile", "No adapter-order implementation for this profile");
    }
    return r;
}
std::wstring quote_windows_argument(std::wstring_view value) {
    require(value.find(L'\0') == std::wstring_view::npos, "invalid_arguments", "NUL in command argument");
    (void)wide_to_utf8(value);
    std::wstring out = L"\""; size_t slashes = 0;
    for (const auto c : value) {
        if (c == L'\\') { ++slashes; continue; }
        if (c == L'\"') { out.append(slashes * 2 + 1, L'\\'); out += c; slashes = 0; continue; }
        out.append(slashes, L'\\'); slashes = 0; out += c;
    }
    out.append(slashes * 2, L'\\'); out += L'\"'; return out;
}
std::wstring windows_command_line(const std::vector<std::wstring>& args) {
    require(!args.empty(), "invalid_arguments", "Empty command line");
    std::wstring line;
    for (const auto& arg : args) {
        require(arg.size() < 32767, "resource_limit", "Argument exceeds UTF-16 command limit");
        if (!line.empty()) line += L' ';
        line += quote_windows_argument(arg);
        require(line.size() < 32767, "resource_limit", "Command line plus NUL exceeds 32767 UTF-16 units");
    }
    return line;
}
std::wstring help_text() {
    return L"bgs-scene-worker-native --mode inventory|capability|run|environment-probe --owned-root ROOT --out NEW_JSON\n"
        L"capability/run: --device-kind hardware|software-regression --expected-device-name NAME --required-msaa 0|1|2|4|8\n"
        L"  --adapter-order high_performance|enum_adapters1 --adapter-index N --luid-high SIGNED32 --luid-low UINT32\n"
        L"  --vendor-id UINT32 --device-id UINT32 --subsystem-id UINT32 --revision UINT32\n"
        L"run: --home NEW_HOME --godot EXE --godot-bytes N --godot-sha256 H\n"
        L"  --godot-profile godot-4.7.2-win64-d3d12/v1 --project STAGED_PROJECT\n"
        L"  --session STARTUP --session-bytes N --session-sha256 H\n"
        L"environment-probe: --home EXISTING_HOME (must already run in its exact constructed 13-variable environment)\n"
        L"run requires a non-breakaway Job; no native lifetime deadline or termination command.\n"
        L"--help is standalone. No other flags, scripts or positional arguments are accepted.\n";
}
} // namespace bgs::scene::managed
