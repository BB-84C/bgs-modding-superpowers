#include "bgs_scene/core.hpp"

#include <charconv>
#include <cmath>
#include <limits>
#include <type_traits>

namespace bgs::scene {
bool is_valid_utf8(std::string_view text) noexcept {
    size_t i = 0;
    while (i < text.size()) {
        const auto c = static_cast<uint8_t>(text[i++]);
        if (c < 0x80) continue;
        uint32_t code{}; size_t extra{}; uint32_t minimum{};
        if (c >= 0xc2 && c <= 0xdf) { code = c & 0x1f; extra = 1; minimum = 0x80; }
        else if (c >= 0xe0 && c <= 0xef) { code = c & 0x0f; extra = 2; minimum = 0x800; }
        else if (c >= 0xf0 && c <= 0xf4) { code = c & 7; extra = 3; minimum = 0x10000; }
        else return false;
        if (extra > text.size() - i) return false;
        for (size_t n = 0; n < extra; ++n) {
            const auto next = static_cast<uint8_t>(text[i++]);
            if ((next & 0xc0) != 0x80) return false;
            code = (code << 6) | (next & 0x3f);
        }
        if (code < minimum || code > 0x10ffff || (code >= 0xd800 && code <= 0xdfff)) return false;
    }
    return true;
}
namespace {
void validate(std::string_view text) {
    if (!is_valid_utf8(text)) throw Error("invalid_arguments", "JSON text must be valid UTF-8");
}
void quoted(std::string& out, std::string_view text) {
    validate(text);
    constexpr char hex[] = "0123456789abcdef";
    out += '"';
    for (unsigned char c : text) {
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (c < 0x20) { out += "\\u00"; out += hex[c >> 4]; out += hex[c & 15]; }
            else out += static_cast<char>(c);
        }
    }
    out += '"';
}
template<class T> void number(std::string& out, T value) {
    char buffer[128];
    auto result = [&] {
        if constexpr (std::is_floating_point_v<T>)
            return std::to_chars(buffer, buffer + sizeof(buffer), value, std::chars_format::general, std::numeric_limits<T>::max_digits10);
        else return std::to_chars(buffer, buffer + sizeof(buffer), value);
    }();
    if (result.ec != std::errc{}) throw Error("unexpected_error", "JSON numeric formatting failed");
    out.append(buffer, result.ptr);
}
}
Json::Json(double value) : value_(value) {
    if (!std::isfinite(value)) throw Error("invalid_arguments", "JSON number must be finite");
}
Json::Json(const char* value) : Json(value ? std::string(value) : throw Error("invalid_arguments", "Null string pointer")) {}
Json::Json(std::string value) : value_(std::move(value)) { validate(std::get<std::string>(value_)); }
Json::Json(Object value) : value_(std::move(value)) {
    for (const auto& [key, unused] : std::get<Object>(value_)) { (void)unused; validate(key); }
}
Json& Json::operator[](std::string_view key) {
    validate(key);
    if (std::holds_alternative<std::nullptr_t>(value_)) value_ = Object{};
    auto* object = std::get_if<Object>(&value_);
    if (!object) throw Error("invalid_arguments", "JSON key access requires object");
    return (*object)[std::string(key)];
}
void Json::push_back(Json value) {
    if (std::holds_alternative<std::nullptr_t>(value_)) value_ = Array{};
    auto* array = std::get_if<Array>(&value_);
    if (!array) throw Error("invalid_arguments", "JSON append requires array");
    array->push_back(std::move(value));
}
void Json::append_dump(std::string& out, size_t depth) const {
    if (depth > 128) throw Error("resource_limit", "JSON nesting exceeds 128 levels");
    std::visit([&](const auto& value) {
        using T = std::decay_t<decltype(value)>;
        if constexpr (std::same_as<T, std::nullptr_t>) out += "null";
        else if constexpr (std::same_as<T, bool>) out += value ? "true" : "false";
        else if constexpr (std::same_as<T, std::string>) quoted(out, value);
        else if constexpr (std::same_as<T, Object>) {
            out += '{'; bool first = true;
            for (const auto& [key, item] : value) {
                if (!first) out += ','; first = false;
                quoted(out,key); out += ':'; item.append_dump(out,depth+1);
            }
            out += '}';
        } else if constexpr (std::same_as<T, Array>) {
            out += '['; bool first = true;
            for (const auto& item : value) {
                if (!first) out += ','; first = false; item.append_dump(out,depth+1);
            }
            out += ']';
        } else number(out,value);
    },value_);
}
std::string Json::dump() const { std::string out; append_dump(out,0); return out; }
} // namespace bgs::scene
