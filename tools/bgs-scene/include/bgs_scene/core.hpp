#pragma once

#include "bgs_scene/json.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace bgs::scene {
class Error : public std::runtime_error {
public:
    Error(std::string code, std::string message, Json context = Json::object());
    const std::string& code() const noexcept { return code_; }
    const Json& context() const noexcept { return context_; }
private:
    std::string code_;
    Json context_;
};
struct SourceFile {
    std::string logical_path;
    std::filesystem::path physical_path; // Runtime evidence, never a discovery default.
    uint64_t size{};
    std::string sha256;
};
struct FileData { SourceFile source; std::vector<uint8_t> bytes; };

// Non-owning little-endian reader. Every read/seek/skip checks before advancing.
// Reader's input span must outlive it. Count multiplication must precede allocation.
class Reader {
public:
    explicit Reader(std::span<const uint8_t> data, std::string label = {});
    size_t offset() const noexcept { return offset_; }
    size_t remaining() const noexcept { return data_.size() - offset_; }
    void require(size_t count) const;
    void seek(size_t offset);
    void skip(size_t count);
    uint8_t u8();
    uint16_t u16();
    uint32_t u32();
    int32_t i32();
    uint64_t u64();
    float f32();
    float f16();
    std::span<const uint8_t> bytes(size_t count);
    std::string string(size_t count); // Raw bytes; validate text at format boundary.
    std::string utf8_string(size_t count);
    std::string sized_string(size_t max_bytes = 1024 * 1024); // u32 length then UTF-8.
private:
    std::span<const uint8_t> data_;
    size_t offset_{};
    std::string label_;
};
size_t checked_multiply(size_t count, size_t stride, std::string_view field);
float half_to_float(uint16_t value) noexcept;
std::string sha256(std::span<const uint8_t> bytes); // Windows BCrypt, lowercase hex.
std::string unique_token(); // Cryptographic random hex; no clocks or global counter.
std::wstring utf8_to_wide(std::string_view text);
std::string wide_to_utf8(std::wstring_view text);
std::filesystem::path path_from_utf8(std::string_view text);
std::string path_to_utf8(const std::filesystem::path& path);

// Backslash -> slash; ASCII case folds. Reject rooted paths, ., .., empty
// components, ADS, wildcard/control characters, trailing spaces/dots and DOS names.
std::string normalize_logical_path(std::string_view path);
// Search case-insensitively for a COMPONENT named materials. Strip the authored
// prefix without opening it; validate the entire retained materials/... suffix.
// Missing materials boundary is unsafe_path (no guessed basename fallback).
std::string normalize_authored_material_path(std::string_view authored);
// Component comparison, ordinal case-insensitive on Windows. Inputs must already
// be absolute canonical paths; equality counts as contained. No prefix matching.
bool path_is_within(const std::filesystem::path& path, const std::filesystem::path& root);

class ResourceProvider {
public:
    virtual ~ResourceProvider() = default;
    virtual std::shared_ptr<const FileData> read(std::string_view logical) = 0;
    virtual std::string scope() const = 0;
};
class FrozenRootProvider final : public ResourceProvider {
public:
    explicit FrozenRootProvider(const std::filesystem::path& root, uint64_t max_file_bytes = 512ULL * 1024 * 1024);
    std::shared_ptr<const FileData> read(std::string_view logical) override;
    void with_mapped_resource(std::string_view logical,
        const std::function<void(const SourceFile&, std::span<const uint8_t>)>&) const;
    // Presence-only probe for dependency discovery; never reads or hashes payload bytes.
    bool contains(std::string_view logical) const;
    std::string scope() const override { return "frozen-root"; }
    const std::filesystem::path& root() const noexcept { return root_; }
private:
    std::filesystem::path root_;
    uint64_t max_file_bytes_;
};

// New-directory only. Requires existing non-root parent. Rejects ALL overlap
// with protected inputs (ancestor OR descendant). Rejects reparse paths.
// Stage is an owned sibling; publish never replaces a competing destination.
// Destructor removes only its unpublished staging tree. cleanup() is the explicit
// error-reporting version; call it on a failure path to report cleanup residue.
class OwnedOutput {
public:
    explicit OwnedOutput(const std::filesystem::path& destination,
        std::span<const std::filesystem::path> protected_inputs = {});
    ~OwnedOutput() noexcept;
    OwnedOutput(const OwnedOutput&) = delete;
    OwnedOutput& operator=(const OwnedOutput&) = delete;
    const std::filesystem::path& staging_path() const noexcept { return staging_; }
    const std::filesystem::path& destination_path() const noexcept { return destination_; }
    std::filesystem::path file_path(std::string_view logical) const; // Does not mkdir.
    void publish();
    void cleanup();
private:
    std::filesystem::path destination_, staging_;
    uint64_t staging_id_{};
    uint32_t staging_volume_{};
    bool published_{};
};
} // namespace bgs::scene
