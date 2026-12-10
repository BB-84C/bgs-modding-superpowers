#pragma once

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <variant>
#include <utility>
#include <vector>

namespace bgs::scene {
// Output only. Strings/keys must be UTF-8; nonfinite numbers are rejected,
// never silently serialized as null. dump() bounds nesting to 128 levels.
class Json {
public:
    using Object = std::map<std::string, Json, std::less<>>;
    using Array = std::vector<Json>;
    Json() = default;
    Json(std::nullptr_t) {}
    Json(bool value) : value_(value) {}
    template<std::signed_integral T> requires (!std::same_as<T, bool>)
    Json(T value) : value_(static_cast<int64_t>(value)) {}
    template<std::unsigned_integral T> requires (!std::same_as<T, bool>)
    Json(T value) : value_(static_cast<uint64_t>(value)) {}
    Json(double value);
    Json(const char* value);
    Json(std::string value);
    Json(std::string_view value) : Json(std::string(value)) {}
    Json(Object value);
    Json(Array value) : value_(std::move(value)) {}
    static Json object() { return Object{}; }
    static Json array() { return Array{}; }
    Json& operator[](std::string_view key);
    void push_back(Json value);
    std::string dump() const;
    bool operator==(const Json&) const = default;
private:
    using Value = std::variant<std::nullptr_t, bool, int64_t, uint64_t, double, std::string, Object, Array>;
    Value value_{nullptr};
    void append_dump(std::string& out, size_t depth) const;
};
bool is_valid_utf8(std::string_view value) noexcept;
} // namespace bgs::scene
