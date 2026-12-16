#include "IPC/Json.h"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <sstream>

namespace wavebridge {

namespace {

void appendEscapedString(std::string& out, const std::string& s) {
    out.push_back('"');
    for (unsigned char c : s) {
        switch (c) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b";  break;
            case '\f': out += "\\f";  break;
            case '\n': out += "\\n";  break;
            case '\r': out += "\\r";  break;
            case '\t': out += "\\t";  break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned int>(c));
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
                break;
        }
    }
    out.push_back('"');
}

class Parser {
public:
    explicit Parser(const std::string& src) : src_(src) {}

    bool parseRoot(JsonValue& out) {
        skipWhitespace();
        if (!parseValue(out)) {
            return false;
        }
        skipWhitespace();
        return pos_ == src_.size();
    }

private:
    void skipWhitespace() {
        while (pos_ < src_.size() && std::isspace(static_cast<unsigned char>(src_[pos_]))) {
            ++pos_;
        }
    }

    bool parseValue(JsonValue& out) {
        skipWhitespace();
        if (pos_ >= src_.size()) {
            return false;
        }
        char c = src_[pos_];
        if (c == 'n') return parseLiteral("null", JsonValue(nullptr), out);
        if (c == 't') return parseLiteral("true", JsonValue(true), out);
        if (c == 'f') return parseLiteral("false", JsonValue(false), out);
        if (c == '"') {
            std::string s;
            if (!parseString(s)) return false;
            out = JsonValue(std::move(s));
            return true;
        }
        if (c == '[') return parseArray(out);
        if (c == '{') return parseObject(out);
        if (c == '-' || std::isdigit(static_cast<unsigned char>(c))) return parseNumber(out);
        return false;
    }

    bool parseLiteral(const char* lit, JsonValue val, JsonValue& out) {
        size_t len = std::char_traits<char>::length(lit);
        if (src_.compare(pos_, len, lit) != 0) {
            return false;
        }
        pos_ += len;
        out = std::move(val);
        return true;
    }

    bool parseString(std::string& out) {
        if (pos_ >= src_.size() || src_[pos_] != '"') {
            return false;
        }
        ++pos_;
        out.clear();
        while (pos_ < src_.size()) {
            char c = src_[pos_++];
            if (c == '"') {
                return true;
            }
            if (c == '\\') {
                if (pos_ >= src_.size()) return false;
                char esc = src_[pos_++];
                switch (esc) {
                    case '"':  out.push_back('"');  break;
                    case '\\': out.push_back('\\'); break;
                    case '/':  out.push_back('/');  break;
                    case 'b':  out.push_back('\b'); break;
                    case 'f':  out.push_back('\f'); break;
                    case 'n':  out.push_back('\n'); break;
                    case 'r':  out.push_back('\r'); break;
                    case 't':  out.push_back('\t'); break;
                    case 'u': {
                        if (pos_ + 4 > src_.size()) return false;
                        unsigned int cp = 0;
                        for (int i = 0; i < 4; ++i) {
                            char h = src_[pos_++];
                            cp <<= 4;
                            if (h >= '0' && h <= '9') cp |= static_cast<unsigned int>(h - '0');
                            else if (h >= 'a' && h <= 'f') cp |= static_cast<unsigned int>(h - 'a' + 10);
                            else if (h >= 'A' && h <= 'F') cp |= static_cast<unsigned int>(h - 'A' + 10);
                            else return false;
                        }
                        if (cp <= 0x7F) {
                            out.push_back(static_cast<char>(cp));
                        } else if (cp <= 0x7FF) {
                            out.push_back(static_cast<char>(0xC0 | ((cp >> 6) & 0x1F)));
                            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                        } else {
                            out.push_back(static_cast<char>(0xE0 | ((cp >> 12) & 0x0F)));
                            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
                            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                        }
                        break;
                    }
                    default:
                        return false;
                }
            } else {
                out.push_back(c);
            }
        }
        return false;
    }

    bool parseNumber(JsonValue& out) {
        const char* start = src_.c_str() + pos_;
        char* end = nullptr;
        double val = std::strtod(start, &end);
        if (end == start || !std::isfinite(val)) {
            return false;
        }
        pos_ = static_cast<size_t>(end - src_.c_str());
        out = JsonValue(val);
        return true;
    }

    bool parseArray(JsonValue& out) {
        ++pos_; // skip '['
        JsonArray arr;
        skipWhitespace();
        if (pos_ < src_.size() && src_[pos_] == ']') {
            ++pos_;
            out = JsonValue(std::move(arr));
            return true;
        }
        while (pos_ < src_.size()) {
            JsonValue elem;
            if (!parseValue(elem)) return false;
            arr.push_back(std::move(elem));
            skipWhitespace();
            if (pos_ >= src_.size()) return false;
            if (src_[pos_] == ']') {
                ++pos_;
                out = JsonValue(std::move(arr));
                return true;
            }
            if (src_[pos_] != ',') return false;
            ++pos_;
        }
        return false;
    }

    bool parseObject(JsonValue& out) {
        ++pos_; // skip '{'
        JsonObject obj;
        skipWhitespace();
        if (pos_ < src_.size() && src_[pos_] == '}') {
            ++pos_;
            out = JsonValue(std::move(obj));
            return true;
        }
        while (pos_ < src_.size()) {
            skipWhitespace();
            std::string key;
            if (!parseString(key)) return false;
            skipWhitespace();
            if (pos_ >= src_.size() || src_[pos_] != ':') return false;
            ++pos_;
            JsonValue val;
            if (!parseValue(val)) return false;
            obj[std::move(key)] = std::move(val);
            skipWhitespace();
            if (pos_ >= src_.size()) return false;
            if (src_[pos_] == '}') {
                ++pos_;
                out = JsonValue(std::move(obj));
                return true;
            }
            if (src_[pos_] != ',') return false;
            ++pos_;
        }
        return false;
    }

    const std::string& src_;
    size_t pos_ = 0;
};

} // namespace

std::string JsonValue::dump() const {
    std::string out;
    out.reserve(128);
    dumpTo(out);
    return out;
}

void JsonValue::dumpTo(std::string& out) const {
    if (isNull()) {
        out += "null";
    } else if (isBool()) {
        out += std::get<bool>(data_) ? "true" : "false";
    } else if (isNumber()) {
        double v = std::get<double>(data_);
        if (!std::isfinite(v)) {
            out += "0";
        } else {
            double intPart = 0.0;
            if (std::modf(v, &intPart) == 0.0 && v >= -9007199254740991.0 && v <= 9007199254740991.0) {
                out += std::to_string(static_cast<int64_t>(intPart));
            } else {
                std::ostringstream oss;
                oss << v;
                out += oss.str();
            }
        }
    } else if (isString()) {
        appendEscapedString(out, std::get<std::string>(data_));
    } else if (isArray()) {
        out.push_back('[');
        const auto& arr = std::get<JsonArray>(data_);
        for (size_t i = 0; i < arr.size(); ++i) {
            if (i > 0) out.push_back(',');
            arr[i].dumpTo(out);
        }
        out.push_back(']');
    } else if (isObject()) {
        out.push_back('{');
        const auto& obj = std::get<JsonObject>(data_);
        bool first = true;
        for (const auto& [k, v] : obj) {
            if (!first) out.push_back(',');
            first = false;
            appendEscapedString(out, k);
            out.push_back(':');
            v.dumpTo(out);
        }
        out.push_back('}');
    }
}

bool JsonValue::parse(const std::string& text, JsonValue& outValue) {
    Parser parser(text);
    return parser.parseRoot(outValue);
}

} // namespace wavebridge
