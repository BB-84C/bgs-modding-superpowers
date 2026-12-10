#pragma once

#include "bgs_scene/core.hpp"
#include <map>
#include <string>
#include <vector>

namespace bgs::scene::managed {
// Internal development entry, not a worker wire protocol or installed API.
using Options = std::map<std::wstring, std::wstring>;
enum class Mode { inventory, capability, run, environment_probe };
struct Request {
    Mode mode{};
    Options values;
    std::filesystem::path owned_root, out, home, godot, project, session;
};

// Pure argument/quoting seams. They neither probe devices nor write files.
Request parse_arguments(const std::vector<std::wstring>& arguments);
std::wstring quote_windows_argument(std::wstring_view argument);
std::wstring windows_command_line(const std::vector<std::wstring>& arguments);
std::wstring help_text();
// All preflight path checks precede allocation of output directories/files.
void preflight(const Request& request);
Json device_inventory();
Json device_capability(const Request& request, bool& supported);
Json environment_probe(const Request& request);
Json run_worker(const Request& request, bool& success);
} // namespace bgs::scene::managed
