// Explicitly permissioned verification executable, never an ordinary CTest.
#ifndef _WIN32
int main() { return 1; } // Platform refusal before any filesystem side effect.
#else
#include "child_launch.hpp"
#include "private_desktop.hpp"
#include <iostream>
#include <set>

using namespace bgs::scene;
using namespace bgs::scene::managed;
namespace {
struct FixtureRequest { Request native; bool parent; };
FixtureRequest fixture_arguments(int argc, wchar_t** argv) {
    require(argc == 11, "invalid_arguments", "Required pairs: --mode parent|environment-probe --owned-root ROOT --home HOME --out OUT --allow-test-root ROOT");
    Options options;
    const std::set<std::wstring> allowed{L"--mode", L"--owned-root", L"--home", L"--out", L"--allow-test-root"};
    for (int i = 1; i < argc; i += 2) {
        require(allowed.contains(argv[i]) && options.emplace(argv[i], argv[i + 1]).second,
            "invalid_arguments", "Unknown or duplicate fixture option");
    }
    const auto& mode = options.at(L"--mode");
    require(mode == L"parent" || mode == L"environment-probe", "invalid_arguments", "Only CPU parent/probe modes exist in this fixture");
    // Remove only the fixture permission and translate only parent dispatch.
    // All actual probe flags/values then pass through the real product parser.
    auto r = parse_arguments({L"--mode", L"environment-probe", L"--owned-root", options.at(L"--owned-root"),
        L"--home", options.at(L"--home"), L"--out", options.at(L"--out")});
    const auto permission = safe_path(options.at(L"--allow-test-root")), root = safe_path(r.owned_root);
    require(path_is_within(permission, root) && path_is_within(root, permission),
        "test_permission_required", "--allow-test-root must bind the exact --owned-root");
    guard_root(root);
    return {std::move(r), mode == L"parent"};
}
void disjoint(const std::filesystem::path& a, const std::filesystem::path& b) {
    require(!path_is_within(a, b) && !path_is_within(b, a), "unsafe_path", "Fixture outputs overlap each other or the executable");
}
void parent_preflight(const Request& r) {
    // Real product output preflight, without an inventory call. Using it twice
    // applies the same protected game/system/cloud/reparse/existing-output rules
    // to both the new home and the parent receipt, before either can be written.
    preflight(parse_arguments({L"--mode", L"inventory", L"--owned-root", r.owned_root.native(), L"--out", r.out.native()}));
    preflight(parse_arguments({L"--mode", L"inventory", L"--owned-root", r.owned_root.native(), L"--out", r.home.native()}));
    disjoint(safe_path(r.home), safe_path(r.out));
    const auto self = self_executable();
    disjoint(safe_path(r.home), self); disjoint(safe_path(r.out), self);
}
Json parent_probe(const Request& r, bool& success) {
    success = false;
    Json data = Json::Object{{"job", require_job()}, {"fixture", "CPU-only same-EXE environment probe"},
        {"allowed_test_root", path_to_utf8(r.owned_root)}, {"native_deadline_ms", nullptr}};
    const auto self = self_executable(); LockedFile self_lock(self, 512ULL * 1024 * 1024);
    data["environment_probe_executable"] = self_lock.descriptor;
    self_lock.bytes.clear(); self_lock.bytes.shrink_to_fit();
    const auto probe_out = r.home / L"environment-probe.json";
    const std::vector<std::wstring> probe_args{self.native(), L"--mode", L"environment-probe", L"--owned-root", r.owned_root.native(),
        L"--out", probe_out.native(), L"--home", r.home.native(), L"--allow-test-root", r.owned_root.native()};
    (void)windows_command_line(probe_args);
    create_directory_new(r.home, r.owned_root);
    auto environment = make_environment(r); data["environment"] = environment.facts;
    with_private_desktop(data, success, [&](const std::wstring& desktop, HDESK) {
        bool child_ok = false;
        data["environment_probe_child"] = spawn_and_wait(r, self, probe_args, environment, desktop, L"environment", child_ok);
        require(child_ok, "environment_error", "Same-EXE CPU probe did not return verified exit zero");
        LockedFile actual_receipt(probe_out, 1024 * 1024);
        data["environment_probe_receipt"] = actual_receipt.descriptor;
        const std::string text(actual_receipt.bytes.begin(), actual_receipt.bytes.end());
        require(is_valid_utf8(text), "environment_error", "Actual probe receipt is not UTF-8");
        // Preserve actual child-produced JSON bytes, not reconstructed facts.
        // The child itself ran the real environment/KnownFolder validator.
        data["environment_probe_receipt_utf8"] = text;
        success = true;
    });
    return data;
}
Json fixture_receipt(bool ok, const Json& data, const Json& error = nullptr) {
    return Json::Object{{"schema", "bgs-scene-managed-cpu-fixture/v1"}, {"mode", "parent"},
        {"ok", ok}, {"data", data}, {"error", error}};
}
}
int wmain(int argc, wchar_t** argv) {
    Request r; bool safe_output = false, parent = false;
    Json data = Json::object();
    try {
        SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
        auto parsed = fixture_arguments(argc, argv); r = std::move(parsed.native); parent = parsed.parent;
        if (parent) parent_preflight(r); else preflight(r);
        // Both parent and child must be in the externally owned non-breakaway Job.
        // Do not allow a standalone invocation to allocate directories/receipts.
        (void)require_job();
        safe_output = true;
        bool success = false;
        if (parent) data = parent_probe(r, success);
        else { data = environment_probe(r); success = true; }
        write_new(r.out, r.owned_root, parent ? fixture_receipt(success, data) : receipt(r, success, data));
        return success ? 0 : 1;
    } catch (const Error& e) {
        const Json error = Json::Object{{"code", e.code()}, {"message", e.what()}, {"context", e.context()}};
        if (safe_output) try { write_new(r.out, r.owned_root, parent ? fixture_receipt(false, data, error) : receipt(r, false, data, error)); } catch (...) {}
        std::cerr << e.code() << ": " << e.what() << '\n'; return 1;
    } catch (const std::exception& e) {
        const Json error = Json::Object{{"code", "native_error"}, {"message", e.what()}};
        if (safe_output) try { write_new(r.out, r.owned_root, parent ? fixture_receipt(false, data, error) : receipt(r, false, data, error)); } catch (...) {}
        std::cerr << "native_error: " << e.what() << '\n'; return 1;
    }
}
#endif
