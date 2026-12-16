#pragma once
// Private strict JSON reader for importers in the foundation build, which links no
// third-party code. RFC 8259 only: no comments, trailing commas, NaN or duplicate keys.
#include <cstddef>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <variant>
#include <vector>
#include <haniya/base/Result.hpp>

namespace haniya::assets::json {
struct Value;
using Array = std::vector<Value>;
using Object = std::map<std::string, Value, std::less<>>;
struct Null {};

struct Value {
    std::variant<Null, bool, double, std::string, std::shared_ptr<Array>, std::shared_ptr<Object>> data;

    bool isObject() const { return std::holds_alternative<std::shared_ptr<Object>>(data); }
    bool isArray() const { return std::holds_alternative<std::shared_ptr<Array>>(data); }
    bool isString() const { return std::holds_alternative<std::string>(data); }
    bool isNumber() const { return std::holds_alternative<double>(data); }
    bool isNull() const { return std::holds_alternative<Null>(data); }
    const Object& object() const { return *std::get<std::shared_ptr<Object>>(data); }
    const Array& array() const { return *std::get<std::shared_ptr<Array>>(data); }
    const std::string& string() const { return std::get<std::string>(data); }
    double number() const { return std::get<double>(data); }
    // Member lookup on an object; null when absent or when this is not an object.
    const Value* find(std::string_view key) const;
};

// Errors are input.corrupt with "byte <offset>: <reason>" as the message.
[[nodiscard]] base::Result<Value> parse(std::string_view text, std::size_t depthLimit = 128);
}
