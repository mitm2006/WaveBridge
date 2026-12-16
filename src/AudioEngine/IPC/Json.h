#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <variant>
#include <vector>

namespace wavebridge {

class JsonValue;
using JsonArray = std::vector<JsonValue>;
using JsonObject = std::map<std::string, JsonValue>;

/**
 * @brief Lightweight RFC-8259 JSON value, parser, and serializer.
 */
class JsonValue {
public:
    using Variant = std::variant<std::nullptr_t, bool, double, std::string, JsonArray, JsonObject>;

    JsonValue() : data_(nullptr) {}
    JsonValue(std::nullptr_t) : data_(nullptr) {}
    JsonValue(bool b) : data_(b) {}
    JsonValue(int i) : data_(static_cast<double>(i)) {}
    JsonValue(uint32_t u) : data_(static_cast<double>(u)) {}
    JsonValue(int64_t i) : data_(static_cast<double>(i)) {}
    JsonValue(double d) : data_(d) {}
    JsonValue(const char* s) : data_(std::string(s ? s : "")) {}
    JsonValue(std::string s) : data_(std::move(s)) {}
    JsonValue(JsonArray arr) : data_(std::move(arr)) {}
    JsonValue(JsonObject obj) : data_(std::move(obj)) {}

    static JsonValue object() { return JsonValue(JsonObject{}); }
    static JsonValue array() { return JsonValue(JsonArray{}); }

    bool isNull() const noexcept { return std::holds_alternative<std::nullptr_t>(data_); }
    bool isBool() const noexcept { return std::holds_alternative<bool>(data_); }
    bool isNumber() const noexcept { return std::holds_alternative<double>(data_); }
    bool isString() const noexcept { return std::holds_alternative<std::string>(data_); }
    bool isArray() const noexcept { return std::holds_alternative<JsonArray>(data_); }
    bool isObject() const noexcept { return std::holds_alternative<JsonObject>(data_); }

    bool asBool(bool fallback = false) const noexcept {
        return isBool() ? std::get<bool>(data_) : fallback;
    }
    double asDouble(double fallback = 0.0) const noexcept {
        return isNumber() ? std::get<double>(data_) : fallback;
    }
    float asFloat(float fallback = 0.0f) const noexcept {
        return isNumber() ? static_cast<float>(std::get<double>(data_)) : fallback;
    }
    int64_t asInt64(int64_t fallback = 0) const noexcept {
        return isNumber() ? static_cast<int64_t>(std::get<double>(data_)) : fallback;
    }
    uint32_t asUInt32(uint32_t fallback = 0) const noexcept {
        if (!isNumber()) return fallback;
        double v = std::get<double>(data_);
        return (v >= 0.0) ? static_cast<uint32_t>(v) : fallback;
    }
    std::string asString(const std::string& fallback = {}) const {
        return isString() ? std::get<std::string>(data_) : fallback;
    }

    const JsonArray& asArray() const {
        static const JsonArray empty;
        return isArray() ? std::get<JsonArray>(data_) : empty;
    }
    JsonArray& asArrayMut() {
        if (!isArray()) data_ = JsonArray{};
        return std::get<JsonArray>(data_);
    }

    const JsonObject& asObject() const {
        static const JsonObject empty;
        return isObject() ? std::get<JsonObject>(data_) : empty;
    }
    JsonObject& asObjectMut() {
        if (!isObject()) data_ = JsonObject{};
        return std::get<JsonObject>(data_);
    }

    bool has(const std::string& key) const {
        if (!isObject()) return false;
        const auto& obj = std::get<JsonObject>(data_);
        return obj.find(key) != obj.end();
    }

    const JsonValue& get(const std::string& key) const {
        static const JsonValue nullVal;
        if (!isObject()) return nullVal;
        const auto& obj = std::get<JsonObject>(data_);
        auto it = obj.find(key);
        return (it != obj.end()) ? it->second : nullVal;
    }

    JsonValue& operator[](const std::string& key) {
        return asObjectMut()[key];
    }

    void pushBack(JsonValue val) {
        asArrayMut().push_back(std::move(val));
    }

    std::string dump() const;
    static bool parse(const std::string& text, JsonValue& outValue);

private:
    void dumpTo(std::string& out) const;
    Variant data_;
};

} // namespace wavebridge
