#include "bgs_scene/core.hpp"

#include <windows.h>
#include <bcrypt.h>
#include <algorithm>
#include <array>
#include <bit>
#include <climits>
#include <limits>

namespace bgs::scene {
Error::Error(std::string code, std::string message, Json context)
    : std::runtime_error(std::move(message)), code_(std::move(code)), context_(std::move(context)) {}
Reader::Reader(std::span<const uint8_t> data, std::string label) : data_(data), label_(std::move(label)) {}
void Reader::require(size_t count) const {
    if (count > remaining()) throw Error("malformed_input", "Read extends past input",
        Json::Object{{"field",label_},{"offset",offset_},{"requested",count},{"remaining",remaining()}});
}
void Reader::seek(size_t offset) {
    if (offset > data_.size()) throw Error("malformed_input", "Seek extends past input", Json::Object{{"field",label_},{"offset",offset}});
    offset_ = offset;
}
void Reader::skip(size_t count) { require(count); offset_ += count; }
std::span<const uint8_t> Reader::bytes(size_t count) { require(count); auto result = data_.subspan(offset_,count); offset_ += count; return result; }
uint8_t Reader::u8() { return bytes(1)[0]; }
uint16_t Reader::u16() { const auto b = bytes(2); return static_cast<uint16_t>(b[0] | (uint16_t(b[1]) << 8)); }
uint32_t Reader::u32() { const auto b = bytes(4); return uint32_t(b[0]) | (uint32_t(b[1]) << 8) | (uint32_t(b[2]) << 16) | (uint32_t(b[3]) << 24); }
int32_t Reader::i32() { return std::bit_cast<int32_t>(u32()); }
uint64_t Reader::u64() { const uint64_t low = u32(); return low | (uint64_t(u32()) << 32); }
float Reader::f32() { return std::bit_cast<float>(u32()); }
float Reader::f16() { return half_to_float(u16()); }
std::string Reader::string(size_t count) { const auto b = bytes(count); return std::string(b.begin(),b.end()); }
std::string Reader::utf8_string(size_t count) {
    const auto start = offset_; auto result = string(count);
    if (!is_valid_utf8(result)) throw Error("malformed_input", "Invalid UTF-8 in input", Json::Object{{"field",label_},{"offset",start}});
    return result;
}
std::string Reader::sized_string(size_t max_bytes) {
    const auto size = u32();
    if (size > max_bytes) throw Error("resource_limit", "String exceeds byte limit", Json::Object{{"field",label_},{"offset",offset_},{"size",size},{"limit",max_bytes}});
    return utf8_string(size);
}
size_t checked_multiply(size_t count, size_t stride, std::string_view field) {
    if (stride && count > SIZE_MAX / stride) throw Error("resource_limit", "Count multiplication overflows", Json::Object{{"field",field},{"count",count},{"stride",stride}});
    return count * stride;
}
float half_to_float(uint16_t value) noexcept {
    const uint32_t sign = uint32_t(value & 0x8000) << 16;
    uint32_t exponent = (value >> 10) & 31, mantissa = value & 1023;
    uint32_t result{};
    if (exponent == 0) {
        if (mantissa == 0) result = sign;
        else {
            int e = -14;
            while ((mantissa & 1024) == 0) { mantissa <<= 1; --e; }
            result = sign | (uint32_t(e+127) << 23) | ((mantissa & 1023) << 13);
        }
    } else if (exponent == 31) result = sign | 0x7f800000 | (mantissa << 13);
    else result = sign | ((exponent + 112) << 23) | (mantissa << 13);
    return std::bit_cast<float>(result);
}
namespace {
void crypto_ok(NTSTATUS status) {
    if (status < 0) throw Error("io_error", "Windows BCrypt operation failed", Json::Object{{"status",static_cast<int64_t>(status)}});
}
std::string hex(std::span<const uint8_t> bytes) {
    constexpr char digits[] = "0123456789abcdef"; std::string out; out.reserve(bytes.size()*2);
    for (auto b : bytes) { out += digits[b >> 4]; out += digits[b & 15]; } return out;
}
}
std::string sha256(std::span<const uint8_t> bytes) {
    struct Algorithm { BCRYPT_ALG_HANDLE h{}; ~Algorithm() { if (h) BCryptCloseAlgorithmProvider(h,0); } } algorithm;
    crypto_ok(BCryptOpenAlgorithmProvider(&algorithm.h,BCRYPT_SHA256_ALGORITHM,nullptr,0));
    DWORD length{}, received{};
    crypto_ok(BCryptGetProperty(algorithm.h,BCRYPT_OBJECT_LENGTH,reinterpret_cast<PUCHAR>(&length),sizeof(length),&received,0));
    std::vector<uint8_t> object(length);
    struct Hash { BCRYPT_HASH_HANDLE h{}; ~Hash() { if (h) BCryptDestroyHash(h); } } hash;
    crypto_ok(BCryptCreateHash(algorithm.h,&hash.h,object.data(),length,nullptr,0,0));
    size_t offset = 0;
    while (offset < bytes.size()) {
        const auto count = static_cast<ULONG>(std::min<size_t>(bytes.size()-offset,ULONG_MAX));
        crypto_ok(BCryptHashData(hash.h,const_cast<PUCHAR>(bytes.data()+offset),count,0)); offset += count;
    }
    std::array<uint8_t,32> digest{};
    crypto_ok(BCryptFinishHash(hash.h,digest.data(),static_cast<ULONG>(digest.size()),0)); return hex(digest);
}
std::string unique_token() {
    std::array<uint8_t,16> random{};
    crypto_ok(BCryptGenRandom(nullptr,random.data(),static_cast<ULONG>(random.size()),BCRYPT_USE_SYSTEM_PREFERRED_RNG)); return hex(random);
}
std::wstring utf8_to_wide(std::string_view text) {
    if (!is_valid_utf8(text)) throw Error("invalid_arguments", "Text is not valid UTF-8");
    if (text.empty()) return {};
    if (text.size() > INT_MAX) throw Error("resource_limit", "UTF-8 text too long");
    const auto size = MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text.data(),static_cast<int>(text.size()),nullptr,0);
    if (!size) throw Error("invalid_arguments", "UTF-8 conversion failed");
    std::wstring result(size,L'\0');
    if (MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text.data(),static_cast<int>(text.size()),result.data(),size) != size)
        throw Error("invalid_arguments", "UTF-8 conversion failed");
    return result;
}
std::string wide_to_utf8(std::wstring_view text) {
    if (text.empty()) return {};
    if (text.size() > INT_MAX) throw Error("resource_limit", "UTF-16 text too long");
    const auto size = WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,text.data(),static_cast<int>(text.size()),nullptr,0,nullptr,nullptr);
    if (!size) throw Error("invalid_arguments", "Invalid UTF-16 text");
    std::string result(size,'\0');
    if (WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,text.data(),static_cast<int>(text.size()),result.data(),size,nullptr,nullptr) != size)
        throw Error("invalid_arguments", "UTF-16 conversion failed");
    return result;
}
std::filesystem::path path_from_utf8(std::string_view text) {
    if (text.find('\0') != std::string_view::npos) throw Error("unsafe_path", "NUL in path");
    return std::filesystem::path(utf8_to_wide(text));
}
std::string path_to_utf8(const std::filesystem::path& path) { return wide_to_utf8(path.native()); }
} // namespace bgs::scene
