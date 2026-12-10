// Parser/quoting only: no file writes, process creation, desktop or GPU calls.
#include "bgs_scene/managed_native.hpp"
#include <windows.h>
#include <shellapi.h>
#include <iostream>

using namespace bgs::scene;
using namespace bgs::scene::managed;
void check(bool ok, const char* message) { if (!ok) throw std::runtime_error(message); }
template<class F> void rejects(F f) {
    try { f(); } catch (const Error&) { return; }
    throw std::runtime_error("Expected rejection");
}
int main() {
    try {
        // Parser-only paths; never opened/created. Use the caller's real cwd.
        const auto cwd = std::filesystem::current_path().native();
        const std::vector<std::wstring> common{L"--mode", L"inventory", L"--owned-root", cwd, L"--out", cwd + L"\\receipt.json"};
        check(parse_arguments(common).mode == Mode::inventory, "inventory");
        auto duplicate = common; duplicate.insert(duplicate.end(), {L"--out", L"ignored"});
        rejects([&] { parse_arguments(duplicate); });
        auto unknown = common; unknown.insert(unknown.end(), {L"--timeout-ms", L"1"});
        rejects([&] { parse_arguments(unknown); });
        auto missing = common; missing.pop_back(); rejects([&] { parse_arguments(missing); });
        auto probe = common; probe[1] = L"environment-probe"; probe.insert(probe.end(), {L"--home", cwd});
        check(parse_arguments(probe).mode == Mode::environment_probe, "probe");
        auto capability = common; capability[1] = L"capability";
        capability.insert(capability.end(), {L"--device-kind", L"hardware", L"--expected-device-name", L"selected device",
            L"--required-msaa", L"0", L"--adapter-order", L"high_performance", L"--adapter-index", L"4294967295",
            L"--luid-high", L"-2147483648", L"--luid-low", L"4294967295", L"--vendor-id", L"0", L"--device-id", L"1",
            L"--subsystem-id", L"2", L"--revision", L"3"});
        const auto set = [](std::vector<std::wstring>& a, const wchar_t* key, const wchar_t* value) {
            for (size_t i = 0; i < a.size(); i += 2) if (a[i] == key) { a[i + 1] = value; return; }
            throw std::runtime_error("test key absent");
        };
        for (const auto* value : {L"0", L"1", L"2", L"4", L"8"}) {
            auto a = capability; set(a, L"--required-msaa", value); check(parse_arguments(a).mode == Mode::capability, "sample enum");
        }
        for (const auto* value : {L"3", L"-1", L"+1", L" 4", L"4294967296"}) {
            auto a = capability; set(a, L"--required-msaa", value); rejects([&] { parse_arguments(a); });
        }
        for (const auto* value : {L"2147483648", L"-2147483649", L"--1"}) {
            auto a = capability; set(a, L"--luid-high", value); rejects([&] { parse_arguments(a); });
        }
        auto run = capability; run[1] = L"run";
        run.insert(run.end(), {L"--home", cwd + L"\\home", L"--godot", cwd + L"\\godot.exe", L"--godot-bytes", L"100",
            L"--godot-sha256", std::wstring(64, L'a'), L"--godot-profile", L"godot-4.7.2-win64-d3d12/v1",
            L"--project", cwd, L"--session", cwd + L"\\startup.json", L"--session-bytes", L"65536",
            L"--session-sha256", std::wstring(64, L'b')});
        check(parse_arguments(run).mode == Mode::run, "run flags");
        auto bad = run; set(bad, L"--session-bytes", L"65537"); rejects([&] { parse_arguments(bad); });
        bad = run; set(bad, L"--godot-profile", L"unknown"); rejects([&] { parse_arguments(bad); });
        bad = run; set(bad, L"--godot-sha256", L"abc"); rejects([&] { parse_arguments(bad); });
        const std::vector<std::wstring> tokens{L"test.exe", L"", L"a b", L"a\\", L"\\\"", L"embedded\"quote", L"\t", L"\u4e2d\u6587"};
        const auto line = windows_command_line(tokens); int count = 0;
        auto parsed = CommandLineToArgvW(line.c_str(), &count);
        check(parsed != nullptr, "Windows argv parse");
        bool match = static_cast<size_t>(count) == tokens.size();
        for (int i = 0; match && i < count; ++i) match = tokens[static_cast<size_t>(i)] == parsed[i];
        LocalFree(parsed); check(match, "Windows quote roundtrip");
        check(windows_command_line({std::wstring(32764, L'x')}).size() == 32766, "maximum command including NUL");
        rejects([&] { windows_command_line({std::wstring(32765, L'x')}); });
        rejects([&] { quote_windows_argument(std::wstring(L"a\0b", 3)); });
        std::cout << "pure argument/Windows quote cases passed\n"; return 0;
    } catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
