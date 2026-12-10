#include "internal.hpp"
#include <iostream>

int wmain(int argc, wchar_t** argv) {
    using namespace bgs::scene;
    using namespace bgs::scene::managed;
    if (argc == 2 && std::wstring_view(argv[1]) == L"--help") {
        std::wcout << help_text(); return 0;
    }
    Request request; bool safe_output = false;
    Json data = Json::object();
    try {
        SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
        std::vector<std::wstring> arguments;
        for (int i = 1; i < argc; ++i) arguments.emplace_back(argv[i]);
        request = parse_arguments(arguments);
        preflight(request); safe_output = true;
        bool success = false;
        // This branch MUST precede any graphics-module load or device creation.
        if (request.mode == Mode::environment_probe) {
            data = environment_probe(request); success = true;
        } else if (request.mode == Mode::inventory) {
            data = device_inventory(); success = true;
        } else if (request.mode == Mode::capability) {
            data = device_capability(request, success);
        } else {
            data = run_worker(request, success);
        }
        write_new(request.out, request.owned_root, receipt(request, success, data));
        return success ? 0 : 1;
    } catch (const Error& e) {
        if (safe_output) try {
            write_new(request.out, request.owned_root, receipt(request, false, data,
                Json::Object{{"code", e.code()}, {"message", e.what()}, {"context", e.context()}}));
        } catch (...) {}
        std::cerr << e.code() << ": " << e.what() << '\n'; return 1;
    } catch (const std::exception& e) {
        if (safe_output) try {
            write_new(request.out, request.owned_root, receipt(request, false, data,
                Json::Object{{"code", "native_error"}, {"message", e.what()}}));
        } catch (...) {}
        std::cerr << "native_error: " << e.what() << '\n'; return 1;
    }
}
