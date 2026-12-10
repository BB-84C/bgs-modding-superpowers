#include "child_launch.hpp"
#include "private_desktop.hpp"
#include <cstring>

namespace bgs::scene::managed {
namespace {
void gui_pe(const std::vector<uint8_t>& image) {
    IMAGE_DOS_HEADER dos{};
    require(image.size() >= sizeof(dos), "invalid_runtime", "Truncated DOS header"); std::memcpy(&dos, image.data(), sizeof(dos));
    require(dos.e_magic == IMAGE_DOS_SIGNATURE && dos.e_lfanew >= 0 && uint64_t(dos.e_lfanew) + sizeof(IMAGE_NT_HEADERS64) <= image.size(),
        "invalid_runtime", "PE header outside locked bytes");
    IMAGE_NT_HEADERS64 nt{}; std::memcpy(&nt, image.data() + dos.e_lfanew, sizeof(nt));
    require(nt.Signature == IMAGE_NT_SIGNATURE && nt.FileHeader.Machine == IMAGE_FILE_MACHINE_AMD64 &&
        (nt.FileHeader.Characteristics & IMAGE_FILE_EXECUTABLE_IMAGE) && !(nt.FileHeader.Characteristics & IMAGE_FILE_DLL) &&
        nt.FileHeader.SizeOfOptionalHeader >= sizeof(IMAGE_OPTIONAL_HEADER64) &&
        nt.OptionalHeader.Magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC && nt.OptionalHeader.Subsystem == IMAGE_SUBSYSTEM_WINDOWS_GUI,
        "invalid_runtime", "Actual AMD64 GUI executable required, not DLL/console wrapper");
}
}
Json run_worker(const Request& r, bool& success) {
    success = false;
    Json result = Json::Object{{"job", require_job()}, {"native_deadline_ms", nullptr},
        {"actual_child_luid_observed", nullptr}, {"native_attachment_samples_observed", nullptr},
        {"root_JobZERO_or_manager_exit_proof", nullptr}, {"input_or_focus_API_used", false}};
    LockedFile runtime(r.godot, 512ULL * 1024 * 1024), startup(r.session, 65536);
    runtime.verify(unsigned_decimal(r.values.at(L"--godot-bytes"), UINT64_MAX), wide_to_utf8(r.values.at(L"--godot-sha256")));
    startup.verify(unsigned_decimal(r.values.at(L"--session-bytes"), UINT64_MAX), wide_to_utf8(r.values.at(L"--session-sha256")));
    gui_pe(runtime.bytes);
    result["GUI_executable"] = runtime.descriptor; result["startup"] = startup.descriptor;
    result["actual_PE_GUI_x64_verified"] = true;
    result["godot_profile"] = wide_to_utf8(r.values.at(L"--godot-profile"));
    result["runtime_qualification_authority"] = "caller source-bound registry; native verifies supplied locked byte pins and profile semantics";
    runtime.bytes.clear(); runtime.bytes.shrink_to_fit(); // Locks survive the entire child lifetime.
    const auto self = self_executable(); LockedFile self_lock(self, 512ULL * 1024 * 1024);
    result["environment_probe_executable"] = self_lock.descriptor;
    self_lock.bytes.clear(); self_lock.bytes.shrink_to_fit();
    const std::vector<std::wstring> worker_args{r.godot.native(), L"--path", r.project.native(), L"--rendering-driver", L"d3d12",
        L"--rendering-method", L"mobile", L"--gpu-index", r.values.at(L"--adapter-index"), L"--audio-driver", L"Dummy",
        L"--xr-mode", L"off", L"--accessibility", L"disabled", L"--disable-render-loop", L"--render-thread", L"safe",
        L"--script", L"res://scene_worker.gd", L"--log-file", (r.home / L"godot.log").native(), L"--",
        L"--session", r.session.native(), L"--session-bytes", r.values.at(L"--session-bytes"), L"--session-sha256", r.values.at(L"--session-sha256")};
    const auto probe_out = r.home / L"environment-probe.json";
    const std::vector<std::wstring> probe_args{self.native(), L"--mode", L"environment-probe", L"--owned-root", r.owned_root.native(),
        L"--out", probe_out.native(), L"--home", r.home.native()};
    (void)windows_command_line(worker_args); (void)windows_command_line(probe_args);
    create_directory_new(r.home, r.owned_root);
    auto environment = make_environment(r); result["environment"] = environment.facts;
    with_private_desktop(result, success, [&](const std::wstring& desktop, HDESK created) {
        bool probe_ok = false;
        result["environment_probe_child"] = spawn_and_wait(r, self, probe_args, environment, desktop, L"environment", probe_ok);
        require(probe_ok, "environment_error", "Same-EXE actual-environment probe failed; no Godot launch");
        result["environment_probe_receipt"] = file_pin(probe_out);
        bool supported = false;
        result["pre_createprocess_capability"] = device_capability(r, supported);
        require(supported, "unsupported_device", "Fresh selected device lacks required formats/samples; no fallback");
        // Persist successful admission before Godot runs; final --out is not
        // published until retained exit, so a long session still has evidence.
        write_new(r.home / L"admission.json", r.owned_root, result);
        result["child"] = spawn_and_wait(r, r.godot, worker_args, environment, desktop, L"child", success);
        if (success) {
            bool audit_failed = false;
            result["private_windows_at_end"] = window_snapshot(created, audit_failed);
            if (audit_failed) success = false;
            result["input_desktop_after"] = wide_to_utf8(input_desktop_name());
        }
    });
    return result;
}
} // namespace bgs::scene::managed
