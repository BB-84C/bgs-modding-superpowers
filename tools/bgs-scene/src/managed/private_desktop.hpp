#pragma once

#include "internal.hpp"
#include <thread>

namespace bgs::scene::managed {
namespace {
// One shared lifecycle for product and CPU fixture; the callback owns only the
// workload. Restore/close and typed failure propagation occur on every path.
template<class Work>
void with_private_desktop(Json& result, bool& success, Work&& work) {
    std::exception_ptr launch_failure;
    std::thread launch([&] {
        HDESK created = nullptr; const auto previous = GetThreadDesktop(GetCurrentThreadId()); bool changed = false;
        try {
            require(previous != nullptr && object_name(GetProcessWindowStation()) == L"WinSta0", "desktop_error", "Actual WinSta0 launch station required");
            const auto input_before = input_desktop_name(); result["input_desktop_before"] = wide_to_utf8(input_before);
            const auto name = L"BgsScenePrivate_" + utf8_to_wide(unique_token());
            auto collision = OpenDesktopW(name.c_str(), 0, FALSE, DESKTOP_READOBJECTS);
            if (collision) { CloseDesktop(collision); throw Error("desktop_error", "Private desktop name exists"); }
            require(GetLastError() == ERROR_FILE_NOT_FOUND, "desktop_error", "Cannot prove private desktop name absent");
            created = CreateDesktopW(name.c_str(), nullptr, nullptr, 0,
                DESKTOP_CREATEWINDOW | DESKTOP_ENUMERATE | DESKTOP_READOBJECTS | DESKTOP_WRITEOBJECTS, nullptr);
            require(created && name != input_before && object_name(created) == name, "desktop_error", "Private non-input desktop creation failed");
            require(SetThreadDesktop(created) != FALSE, "desktop_error", "Dedicated launch thread desktop assignment failed"); changed = true;
            require(object_name(GetThreadDesktop(GetCurrentThreadId())) == name, "desktop_error", "Launch thread desktop readback mismatch");
            result["desktop_name"] = wide_to_utf8(name); result["non_input_desktop_verified"] = true;
            const auto desktop = L"WinSta0\\" + name;
            work(desktop, created);
        } catch (const Error& e) {
            launch_failure = std::current_exception();
            result["launch_error"] = e.what(); result["launch_error_code"] = e.code(); success = false;
        } catch (const std::exception& e) { result["launch_error"] = e.what(); success = false; }
        catch (...) { result["launch_error"] = "Non-standard launch exception"; success = false; }
        const bool restored = !changed || SetThreadDesktop(previous) != FALSE;
        result["launch_thread_desktop_restored"] = restored;
        const bool closed = !created || CloseDesktop(created) != FALSE;
        result["private_desktop_handle_closed"] = closed; result["private_desktop_destroyed_claimed"] = false;
        result["cleanup_did_not_terminate_anything"] = true;
        if (!restored || !closed) success = false;
    });
    launch.join(); // The manager owns this native root, never a short-lived CLI.
    result["bounds"] = "Private desktop is not GPU/cache isolation; original manager Job/journal and witness remain authoritative";
    if (launch_failure) {
        try { std::rethrow_exception(launch_failure); }
        catch (const Error& e) {
            // main's existing Error handler publishes the original typed code in
            // the top-level error envelope, with both launch and cleanup facts.
            throw Error(e.code(), e.what(), Json::Object{{"launch", e.context()}, {"run", result}});
        }
    }
}
} // namespace
} // namespace bgs::scene::managed
