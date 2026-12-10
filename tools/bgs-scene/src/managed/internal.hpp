#pragma once

#include "bgs_scene/managed_native.hpp"
#include <windows.h>
#include <utility>

namespace bgs::scene::managed {
namespace fs = std::filesystem;
void require(bool condition, const char* code, const char* message);
struct Handle {
    HANDLE value{INVALID_HANDLE_VALUE};
    explicit Handle(HANDLE h = INVALID_HANDLE_VALUE) noexcept : value(h) {}
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    Handle(Handle&& other) noexcept : value(std::exchange(other.value, INVALID_HANDLE_VALUE)) {}
    Handle& operator=(Handle&& other) noexcept {
        if (this != &other) { close(); value = std::exchange(other.value, INVALID_HANDLE_VALUE); }
        return *this;
    }
    ~Handle() { close(); }
    bool valid() const noexcept { return value && value != INVALID_HANDLE_VALUE; }
    bool close() noexcept {
        if (!valid()) return true;
        if (!CloseHandle(value)) return false;
        value = INVALID_HANDLE_VALUE;
        return true;
    }
};
uint64_t unsigned_decimal(std::wstring_view text, uint64_t maximum);
int32_t signed_word(std::wstring_view text);
uint32_t word(const Request& request, const wchar_t* key);
fs::path safe_path(const fs::path& path);
bool path_exists(const fs::path& path);
void guard_root(const fs::path& root);
void guard_output(const fs::path& path, const fs::path& root, bool parent_required = true);
void create_directory_new(const fs::path& path, const fs::path& root);
void write_new(const fs::path& path, const fs::path& root, const Json& value);
struct LockedFile {
    Handle handle;
    std::vector<uint8_t> bytes;
    Json descriptor;
    LockedFile(const fs::path& path, uint64_t maximum);
    void verify(uint64_t size, std::string_view sha) const;
};
Json file_pin(const fs::path& path);
Json process_identity(HANDLE process);
Json require_job();
std::wstring object_name(HANDLE object);
std::wstring input_desktop_name();
fs::path self_executable();
struct Environment {
    std::vector<wchar_t> block;
    Json facts;
};
Environment make_environment(const Request& request);
Json receipt(const Request& request, bool ok, const Json& data, const Json& error = nullptr);
} // namespace bgs::scene::managed
