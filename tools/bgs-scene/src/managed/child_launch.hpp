#pragma once

// Private CPU launch mechanics shared by the product and explicit verification
// fixture. No device/Godot orchestration lives in this header.
#include "internal.hpp"
#include "post_create.hpp"
#include "launch_support.hpp"
#include <iterator>

namespace bgs::scene::managed {
namespace {
Json argv_json(const std::vector<std::wstring>& args) {
    Json result = Json::array(); for (const auto& arg : args) result.push_back(wide_to_utf8(arg)); return result;
}
struct Attributes {
    std::vector<uint8_t> memory;
    StdioHandleList<HANDLE> handles;
    LPPROC_THREAD_ATTRIBUTE_LIST list = nullptr;
    Attributes(HANDLE in, HANDLE out, HANDLE err) : handles(in, out, err) {
        SIZE_T size = 0; InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
        require(size > 0, "process_error", "Handle-list allocation size unavailable"); memory.resize(size);
        auto* candidate = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(memory.data());
        require(InitializeProcThreadAttributeList(candidate, 1, 0, &size) != FALSE, "process_error", "Handle-list initialization failed");
        list = candidate;
        if (!UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, handles.data(), handles.byte_size(), nullptr, nullptr)) {
            DeleteProcThreadAttributeList(list); list = nullptr;
            throw Error("process_error", "Explicit three-stdio handle list failed");
        }
    }
    Attributes(const Attributes&) = delete;
    ~Attributes() { if (list) DeleteProcThreadAttributeList(list); }
};
Handle stdio_file(const Request& r, const fs::path& path, SECURITY_ATTRIBUTES& attributes) {
    guard_output(path, r.owned_root);
    Handle result(CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, &attributes, CREATE_NEW,
        FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    require(result.valid(), "io_error", "Exclusive owned stdio creation failed"); return result;
}
Json handle_observation(HANDLE handle, const char* role) {
    DWORD flags = 0; SetLastError(ERROR_SUCCESS);
    const bool queried = GetHandleInformation(handle, &flags) != FALSE;
    const auto query_error = queried ? ERROR_SUCCESS : GetLastError();
    SetLastError(ERROR_SUCCESS);
    const auto type = GetFileType(handle); const auto type_error = GetLastError();
    return Json::Object{{"role", role}, {"value", static_cast<uint64_t>(reinterpret_cast<uintptr_t>(handle))},
        {"get_handle_information_ok", queried}, {"handle_flags", flags}, {"handle_query_error", query_error},
        {"inheritable", queried ? Json((flags & HANDLE_FLAG_INHERIT) != 0) : Json(nullptr)},
        {"file_type", type}, {"file_type_error", type_error},
        {"scope", "pre-call live stdio handle observation, not persistent process identity"}};
}
Json system_error_message(DWORD error) {
    wchar_t text[2048]{};
    constexpr DWORD flags = FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS;
    SetLastError(ERROR_SUCCESS);
    const auto count = FormatMessageW(flags, nullptr, error, 0, text, static_cast<DWORD>(std::size(text)), nullptr);
    const auto format_error = count ? ERROR_SUCCESS : GetLastError();
    Json result = Json::Object{{"source", "FormatMessageW system table; inserts ignored"},
        {"available", false}, {"text", nullptr}, {"format_message_error", format_error}};
    if (count) {
        try { result["text"] = wide_to_utf8(std::wstring_view(text, count)); result["available"] = true; }
        catch (const std::exception&) { result["encoding_error"] = "System message could not be represented as strict UTF-8"; }
    }
    return result;
}
// Successfully admitted children retain their original HANDLE until actual exit.
// Failed post-create admission returns promptly, without waiting or terminating;
// the manager owns disposal of the Job and its possibly suspended descendants.
Json spawn_and_wait(const Request& r, const fs::path& exe, const std::vector<std::wstring>& args,
                    Environment& environment, const std::wstring& desktop, const wchar_t* prefix, bool& success) {
    success = false;
    auto command = windows_command_line(args); // Length/quoting before stdio writes.
    const auto base = r.home / prefix;
    SECURITY_ATTRIBUTES inheritable{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    Handle in(CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &inheritable, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
    require(in.valid(), "process_error", "Null stdin handle unavailable");
    auto out = stdio_file(r, fs::path(base.native() + L".stdout.log"), inheritable);
    auto err = stdio_file(r, fs::path(base.native() + L".stderr.log"), inheritable);
    Attributes attributes(in.value, out.value, err.value);
    STARTUPINFOEXW startup{}; startup.StartupInfo.cb = sizeof(startup); startup.lpAttributeList = attributes.list;
    auto desktop_arg = desktop; startup.StartupInfo.lpDesktop = desktop_arg.data();
    startup.StartupInfo.dwFlags = STARTF_USESHOWWINDOW | STARTF_USESTDHANDLES; startup.StartupInfo.wShowWindow = SW_HIDE;
    startup.StartupInfo.hStdInput = in.value; startup.StartupInfo.hStdOutput = out.value; startup.StartupInfo.hStdError = err.value;
    constexpr DWORD flags = CREATE_SUSPENDED | CREATE_UNICODE_ENVIRONMENT | EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW;
    Json result = Json::Object{{"argv", argv_json(args)}, {"created_child_pid", nullptr}, {"created_child_tid", nullptr},
        {"created_suspended", false}, {"creation_flags", flags}, {"breakaway_requested", false},
        {"inherited_handle_list_count", 3}, {"lpDesktop", wide_to_utf8(desktop)}, {"child_resumed", false},
        {"retained_exit_readback_attempted", false}, {"child_exit_verified", false}, {"native_deadline_ms", nullptr}};
    Json stdio = Json::array();
    stdio.push_back(handle_observation(startup.StartupInfo.hStdInput, "stdin"));
    stdio.push_back(handle_observation(startup.StartupInfo.hStdOutput, "stdout"));
    stdio.push_back(handle_observation(startup.StartupInfo.hStdError, "stderr"));
    size_t environment_count = 0;
    for (size_t i = 0; i + 1 < environment.block.size(); ++i) if (environment.block[i] == 0) ++environment_count;
    const bool double_nul = environment.block.size() >= 2 && environment.block.back() == 0 && environment.block[environment.block.size() - 2] == 0;
    result["creation_attempt"] = Json::Object{{"stage", "CreateProcessW"}, {"child_role", wide_to_utf8(prefix)},
        {"executable", path_to_utf8(exe)}, {"cwd", path_to_utf8(r.home)}, {"command_line", wide_to_utf8(command)},
        {"command_line_utf16_units_including_nul", command.size() + 1}, {"inherit_handles", true},
        {"startup_cb", startup.StartupInfo.cb}, {"startup_flags", startup.StartupInfo.dwFlags},
        {"show_window", startup.StartupInfo.wShowWindow}, {"stdio_handles", stdio},
        {"handle_list_storage", "Attributes member, retained until DeleteProcThreadAttributeList"},
        {"environment_entry_count", environment_count}, {"environment_utf16_units", environment.block.size()},
        {"environment_double_nul", double_nul}, {"environment_inherited_from_parent", false}};
    PROCESS_INFORMATION pi{};
    const auto attempt = capture_creation([&] {
        return CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, TRUE, flags, environment.block.data(), r.home.c_str(),
            &startup.StartupInfo, &pi) != FALSE;
    }, [] { return GetLastError(); });
    if (!attempt.created) {
        // capture_creation saved the failure code before formatting or any other
        // Win32 query. PROCESS_INFORMATION is not evidence of a created child.
        result["process_created"] = false; result["failure_stage"] = "CreateProcessW";
        result["process_created_scope"] = "CreateProcessW returned FALSE; no successful child HANDLE/PID returned; not a kernel creation-history claim";
        result["win32_error"] = attempt.error;
        result["win32_message"] = system_error_message(attempt.error);
        result["error"] = Json::Object{{"code", "process_error"}, {"message", "CreateProcessW failed"},
            {"context", Json::Object{{"api", "CreateProcessW"}, {"win32_error", attempt.error}}}};
        result["failure_receipt_publication_state"] = "attempting";
        try {
            write_new(fs::path(base.native() + L"-launch-failed.json"), r.owned_root, result);
            result["failure_receipt_publication_state"] = "published";
        } catch (const Error& e) {
            result["failure_receipt_publication_state"] = "failed";
            result["failure_reporting_error"] = Json::Object{{"code", e.code()}, {"message", e.what()}, {"context", e.context()}};
        } catch (const std::exception& e) {
            result["failure_receipt_publication_state"] = "failed";
            result["failure_reporting_error"] = Json::Object{{"code", "native_error"}, {"message", e.what()}};
        } catch (...) {
            result["failure_receipt_publication_state"] = "failed";
            result["failure_reporting_error"] = Json::Object{{"code", "native_error"}, {"message", "Non-standard receipt publication failure"}};
        }
        throw Error("process_error", "CreateProcessW failed", std::move(result));
    }
    Handle process(pi.hProcess), primary(pi.hThread);
    bool resumed = false, resume_attempted = false;
    DWORD resume_previous = DWORD(-1), resume_error = ERROR_SUCCESS;
    const char* admission_step = "identity";
    bool failure_publish_attempted = false, failure_published = false;
    const auto admission = admit_created_child([&] {
        result["process_created"] = true; result["created_suspended"] = true;
        result["created_child_pid"] = pi.dwProcessId; result["created_child_tid"] = pi.dwThreadId;
        result["child_identity"] = process_identity(process.value);
        admission_step = "job";
        BOOL member = FALSE;
        require(IsProcessInJob(process.value, nullptr, &member) && member, "job_error", "Child did not inherit manager Job");
        result["child_inherited_Job_observed"] = true;
        admission_step = "created_receipt";
        write_new(fs::path(base.native() + L"-created.json"), r.owned_root, result);
        admission_step = "resume";
        resume_attempted = true; SetLastError(ERROR_SUCCESS);
        resume_previous = ResumeThread(primary.value); resume_error = GetLastError();
        resumed = resume_previous == 1;
        require(resumed, "process_error", "Unexpected primary-thread suspension count");
        result["child_resumed"] = true;
    }, [&](const std::exception_ptr& failure) {
        // Capture creation identity independently of IsProcessInJob, then release
        // our handles BEFORE fallible JSON/publication. No exit claim or PID kill.
        FILETIME creation{}, exit{}, kernel{}, user{};
        const bool identity_available = GetProcessTimes(process.value, &creation, &exit, &kernel, &user) != FALSE;
        const auto identity_error = identity_available ? ERROR_SUCCESS : GetLastError();
        const bool process_closed = process.close(), thread_closed = primary.close();
        result["created_child_pid"] = pi.dwProcessId; result["created_child_tid"] = pi.dwThreadId;
        result["failure_child_creation_time_filetime"] = identity_available
            ? Json((uint64_t(creation.dwHighDateTime) << 32) | creation.dwLowDateTime) : Json(nullptr);
        result["failure_identity_query_error"] = identity_error;
        result["post_create_admission_failed"] = true; result["failure_stage"] = admission_step;
        result["resume_attempted"] = resume_attempted;
        result["resume_previous_suspend_count"] = resume_attempted ? Json(resume_previous) : Json(nullptr);
        result["resume_win32_error"] = resume_attempted ? Json(resume_error) : Json(nullptr);
        result["child_resumed"] = resumed;
        result["child_suspension_state"] = !resume_attempted ? "not_resumed_by_native"
            : resumed ? "resumed" : resume_previous == 0 ? "already_unsuspended"
            : resume_previous == DWORD(-1) ? "resume_failed_state_unknown" : "remaining_suspend_count_positive";
        result["external_manager_disposition_required"] = true;
        result["child_exit_verified"] = false; result["retained_exit_readback_attempted"] = false;
        result["child_process_handle_closed"] = process_closed; result["child_thread_handle_closed"] = thread_closed;
        result["cleanup_did_not_terminate_anything"] = true;
        try { std::rethrow_exception(failure); }
        catch (const Error& e) {
            result["launch_error"] = e.what(); result["launch_error_code"] = e.code(); result["launch_error_context"] = e.context();
        }
        catch (const std::exception& e) { result["launch_error"] = e.what(); }
        catch (...) { result["launch_error"] = "Non-standard post-create admission exception"; }
        // This file's own snapshot precedes its publication. The returned/final
        // record below reports the actual publication outcome, including failure.
        result["failure_receipt_publication_state"] = "attempting";
        failure_publish_attempted = true;
        write_new(fs::path(base.native() + L"-launch-failed.json"), r.owned_root, result);
        failure_published = true;
    });
    if (!admission.admitted) {
        result["failure_reporting_completed"] = admission.failure_reporting_completed;
        result["failure_receipt_published"] = failure_published;
        result["failure_receipt_publication_state"] = failure_published ? "published"
            : failure_publish_attempted ? "failed" : "not_attempted";
        if (admission.reporting_failure) {
            try { std::rethrow_exception(admission.reporting_failure); }
            catch (const Error& e) {
                result["failure_reporting_error"] = e.what(); result["failure_reporting_error_code"] = e.code();
            }
            catch (const std::exception& e) { result["failure_reporting_error"] = e.what(); }
            catch (...) { result["failure_reporting_error"] = "Non-standard failure reporting exception"; }
        }
        // success remains false even if publication failed. In particular, never
        // emit an *-exited receipt or wait for this possibly suspended child.
        return result;
    }
    result["retained_exit_readback_attempted"] = true;
    SetLastError(ERROR_SUCCESS);
    const auto waited = WaitForSingleObject(process.value, INFINITE); const auto wait_error = GetLastError();
    result["retained_exit_wait_result"] = waited; result["retained_exit_wait_error"] = wait_error;
    result["retained_exit_wait_signaled"] = waited == WAIT_OBJECT_0;
    if (waited == WAIT_OBJECT_0) {
        DWORD code = STILL_ACTIVE;
        SetLastError(ERROR_SUCCESS);
        const bool read = GetExitCodeProcess(process.value, &code) != FALSE;
        const auto code_error = GetLastError();
        result["retained_exit_code_readback_ok"] = read;
        result["retained_exit_code_error"] = code_error;
        result["child_exit_verified"] = read;
        if (read) {
            result["child_exit_code"] = code;
            result["child_identity_after_exit"] = process_identity(process.value);
            success = resumed && code == 0;
        }
    }
    const bool process_closed = process.close(), thread_closed = primary.close();
    result["child_process_handle_closed"] = process_closed;
    result["child_thread_handle_closed"] = thread_closed;
    if (!process_closed || !thread_closed) success = false;
    result["cleanup_did_not_terminate_anything"] = true;
    write_new(fs::path(base.native() + L"-exited.json"), r.owned_root, result);
    return result;
}
struct WindowSnapshot {
    Json rows = Json::array(); size_t count = 0; bool stopped = false, exception = false;
};
BOOL CALLBACK window_row(HWND window, LPARAM pointer) {
    auto& snapshot = *reinterpret_cast<WindowSnapshot*>(pointer);
    if (++snapshot.count > 256) { snapshot.stopped = true; return FALSE; }
    try {
        DWORD pid = 0; const auto tid = GetWindowThreadProcessId(window, &pid);
        wchar_t cls[256]{}, title[512]{};
        const auto nc = GetClassNameW(window, cls, 256), nt = GetWindowTextW(window, title, 512);
        snapshot.rows.push_back(Json::Object{{"pid", pid}, {"tid", tid}, {"class", wide_to_utf8(cls)}, {"title", wide_to_utf8(title)},
            {"visible", IsWindowVisible(window) != FALSE}, {"modal_candidate_class32770", std::wstring_view(cls) == L"#32770"},
            {"class_may_be_truncated", nc == 255}, {"title_may_be_truncated", nt == 511}});
    } catch (...) { snapshot.stopped = snapshot.exception = true; return FALSE; }
    return TRUE;
}
Json window_snapshot(HDESK desktop, bool& fatal) {
    WindowSnapshot snapshot; SetLastError(ERROR_SUCCESS);
    const auto ok = EnumDesktopWindows(desktop, window_row, reinterpret_cast<LPARAM>(&snapshot)); const auto error = GetLastError();
    const bool complete = ok && !snapshot.stopped;
    const bool empty_unconfirmed = !ok && error == ERROR_SUCCESS && snapshot.count == 0 && !snapshot.stopped;
    fatal = !complete && !empty_unconfirmed;
    return Json::Object{{"windows", snapshot.rows}, {"callback_count", snapshot.count}, {"enum_return_bool", ok != FALSE},
        {"win32_error", error}, {"callback_stopped", snapshot.stopped}, {"callback_exception", snapshot.exception},
        {"enumeration_complete", complete}, {"absence_authoritative", complete && snapshot.count == 0},
        {"empty_unconfirmed", empty_unconfirmed}, {"fatal_audit_error", fatal},
        {"scope", "single bounded private-desktop snapshot only; FALSE/error0/zero callbacks is not authoritative absence"}};
}
} // namespace
} // namespace bgs::scene::managed
