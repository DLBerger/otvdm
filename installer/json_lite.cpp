#include "json_lite.h"

#include <cctype>
#include <cstdlib>
#include <iomanip>
#include <sstream>

namespace {

class Parser {
public:
    explicit Parser(const std::string& s) : s_(s) {}

    bool ParseRoot(JsonValue& out, std::string& err) {
        SkipWs();
        if (!ParseValue(out, err)) return false;
        SkipWs();
        if (pos_ != s_.size()) {
            err = "Unexpected trailing characters at offset " + std::to_string(pos_);
            return false;
        }
        return true;
    }

private:
    const std::string& s_;
    size_t pos_ = 0;

    void SkipWs() {
        while (pos_ < s_.size()) {
            char c = s_[pos_];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                ++pos_;
            } else {
                break;
            }
        }
    }

    bool Match(char c) {
        if (pos_ < s_.size() && s_[pos_] == c) {
            ++pos_;
            return true;
        }
        return false;
    }

    bool ParseValue(JsonValue& out, std::string& err) {
        SkipWs();
        if (pos_ >= s_.size()) {
            err = "Unexpected end of JSON";
            return false;
        }
        char c = s_[pos_];
        if (c == '{') return ParseObject(out, err);
        if (c == '[') return ParseArray(out, err);
        if (c == '"') {
            std::string str;
            if (!ParseString(str, err)) return false;
            out = JsonValue::MakeString(std::move(str));
            return true;
        }
        if (c == 't' && s_.compare(pos_, 4, "true") == 0) {
            pos_ += 4;
            out = JsonValue::MakeBool(true);
            return true;
        }
        if (c == 'f' && s_.compare(pos_, 5, "false") == 0) {
            pos_ += 5;
            out = JsonValue::MakeBool(false);
            return true;
        }
        if (c == 'n' && s_.compare(pos_, 4, "null") == 0) {
            pos_ += 4;
            out = JsonValue::MakeNull();
            return true;
        }
        if (c == '-' || std::isdigit(static_cast<unsigned char>(c))) {
            return ParseNumber(out, err);
        }
        err = std::string("Unexpected character '") + c + "' at offset " + std::to_string(pos_);
        return false;
    }

    static void AppendUtf8(std::string& out, uint32_t cp) {
        if (cp <= 0x7F) {
            out.push_back(static_cast<char>(cp));
        } else if (cp <= 0x7FF) {
            out.push_back(static_cast<char>(0xC0 | ((cp >> 6) & 0x1F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else if (cp <= 0xFFFF) {
            out.push_back(static_cast<char>(0xE0 | ((cp >> 12) & 0x0F)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else {
            out.push_back(static_cast<char>(0xF0 | ((cp >> 18) & 0x07)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
    }

    bool ParseHex4(uint32_t& out, std::string& err) {
        if (pos_ + 4 > s_.size()) {
            err = "Incomplete \\uXXXX escape";
            return false;
        }
        uint32_t val = 0;
        for (int i = 0; i < 4; ++i) {
            char c = s_[pos_++];
            val <<= 4;
            if (c >= '0' && c <= '9') val |= static_cast<uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') val |= static_cast<uint32_t>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') val |= static_cast<uint32_t>(c - 'A' + 10);
            else {
                err = "Invalid hex digit in \\uXXXX escape";
                return false;
            }
        }
        out = val;
        return true;
    }

    bool ParseString(std::string& out, std::string& err) {
        if (!Match('"')) {
            err = "Expected '\"'";
            return false;
        }
        out.clear();
        while (pos_ < s_.size()) {
            char c = s_[pos_++];
            if (c == '"') return true;
            if (c == '\\') {
                if (pos_ >= s_.size()) {
                    err = "Unterminated escape in string";
                    return false;
                }
                char esc = s_[pos_++];
                switch (esc) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'u': {
                    uint32_t cp = 0;
                    if (!ParseHex4(cp, err)) return false;
                    if (cp >= 0xD800 && cp <= 0xDBFF && pos_ + 2 <= s_.size() &&
                        s_[pos_] == '\\' && s_[pos_ + 1] == 'u') {
                        pos_ += 2;
                        uint32_t low = 0;
                        if (!ParseHex4(low, err)) return false;
                        if (low >= 0xDC00 && low <= 0xDFFF) {
                            cp = 0x10000 + (((cp - 0xD800) << 10) | (low - 0xDC00));
                        }
                    }
                    AppendUtf8(out, cp);
                    break;
                }
                default:
                    err = std::string("Invalid escape '\\") + esc + "'";
                    return false;
                }
            } else {
                out.push_back(c);
            }
        }
        err = "Unterminated string";
        return false;
    }

    bool ParseNumber(JsonValue& out, std::string& err) {
        size_t start = pos_;
        bool isFloat = false;
        if (s_[pos_] == '-') ++pos_;
        if (pos_ >= s_.size() || !std::isdigit(static_cast<unsigned char>(s_[pos_]))) {
            err = "Invalid number at offset " + std::to_string(start);
            return false;
        }
        while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) ++pos_;
        if (pos_ < s_.size() && s_[pos_] == '.') {
            isFloat = true;
            ++pos_;
            if (pos_ >= s_.size() || !std::isdigit(static_cast<unsigned char>(s_[pos_]))) {
                err = "Invalid decimal in number";
                return false;
            }
            while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) ++pos_;
        }
        if (pos_ < s_.size() && (s_[pos_] == 'e' || s_[pos_] == 'E')) {
            isFloat = true;
            ++pos_;
            if (pos_ < s_.size() && (s_[pos_] == '+' || s_[pos_] == '-')) ++pos_;
            if (pos_ >= s_.size() || !std::isdigit(static_cast<unsigned char>(s_[pos_]))) {
                err = "Invalid exponent in number";
                return false;
            }
            while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) ++pos_;
        }

        std::string token = s_.substr(start, pos_ - start);
        if (isFloat) {
            char* endPtr = nullptr;
            double d = std::strtod(token.c_str(), &endPtr);
            if (endPtr != token.c_str() + token.size()) {
                err = "Failed to parse float: " + token;
                return false;
            }
            out = JsonValue::MakeDouble(d);
        } else {
            char* endPtr = nullptr;
            long long i = std::strtoll(token.c_str(), &endPtr, 10);
            if (endPtr != token.c_str() + token.size()) {
                err = "Failed to parse int: " + token;
                return false;
            }
            out = JsonValue::MakeInt(static_cast<int64_t>(i));
        }
        return true;
    }

    bool ParseArray(JsonValue& out, std::string& err) {
        if (!Match('[')) return false;
        JsonValue::Array arr;
        SkipWs();
        if (Match(']')) {
            out = JsonValue::MakeArray(std::move(arr));
            return true;
        }
        while (true) {
            JsonValue elem;
            if (!ParseValue(elem, err)) return false;
            arr.push_back(std::move(elem));
            SkipWs();
            if (Match(']')) break;
            if (!Match(',')) {
                err = "Expected ',' or ']' in array at offset " + std::to_string(pos_);
                return false;
            }
        }
        out = JsonValue::MakeArray(std::move(arr));
        return true;
    }

    bool ParseObject(JsonValue& out, std::string& err) {
        if (!Match('{')) return false;
        JsonValue::Object obj;
        SkipWs();
        if (Match('}')) {
            out = JsonValue::MakeObject(std::move(obj));
            return true;
        }
        while (true) {
            SkipWs();
            std::string key;
            if (!ParseString(key, err)) return false;
            SkipWs();
            if (!Match(':')) {
                err = "Expected ':' after key at offset " + std::to_string(pos_);
                return false;
            }
            JsonValue val;
            if (!ParseValue(val, err)) return false;
            obj.emplace_back(std::move(key), std::move(val));
            SkipWs();
            if (Match('}')) break;
            if (!Match(',')) {
                err = "Expected ',' or '}' in object at offset " + std::to_string(pos_);
                return false;
            }
        }
        out = JsonValue::MakeObject(std::move(obj));
        return true;
    }
};

void WriteEscapedString(std::ostringstream& oss, const std::string& s) {
    oss << '"';
    for (unsigned char c : s) {
        switch (c) {
        case '"': oss << "\\\""; break;
        case '\\': oss << "\\\\"; break;
        case '\b': oss << "\\b"; break;
        case '\f': oss << "\\f"; break;
        case '\n': oss << "\\n"; break;
        case '\r': oss << "\\r"; break;
        case '\t': oss << "\\t"; break;
        default:
            if (c < 0x20) {
                oss << "\\u" << std::hex << std::setw(4) << std::setfill('0')
                    << static_cast<int>(c) << std::dec;
            } else {
                oss << static_cast<char>(c);
            }
            break;
        }
    }
    oss << '"';
}

void DumpImpl(std::ostringstream& oss, const JsonValue& v, int indent, int depth) {
    auto writeIndent = [&](int d) {
        if (indent > 0) {
            oss << std::string(static_cast<size_t>(d * indent), ' ');
        }
    };

    switch (v.type) {
    case JsonValue::Type::Null:
        oss << "null";
        break;
    case JsonValue::Type::Bool:
        oss << (v.boolVal ? "true" : "false");
        break;
    case JsonValue::Type::Int:
        oss << v.intVal;
        break;
    case JsonValue::Type::Double:
        oss << v.doubleVal;
        break;
    case JsonValue::Type::String:
        WriteEscapedString(oss, v.strVal);
        break;
    case JsonValue::Type::Array:
        if (v.arrVal.empty()) {
            oss << "[]";
        } else {
            oss << '[';
            if (indent > 0) oss << '\n';
            for (size_t i = 0; i < v.arrVal.size(); ++i) {
                writeIndent(depth + 1);
                DumpImpl(oss, v.arrVal[i], indent, depth + 1);
                if (i + 1 < v.arrVal.size()) oss << ',';
                if (indent > 0) oss << '\n';
            }
            writeIndent(depth);
            oss << ']';
        }
        break;
    case JsonValue::Type::Object:
        if (v.objVal.empty()) {
            oss << "{}";
        } else {
            oss << '{';
            if (indent > 0) oss << '\n';
            for (size_t i = 0; i < v.objVal.size(); ++i) {
                writeIndent(depth + 1);
                WriteEscapedString(oss, v.objVal[i].first);
                oss << (indent > 0 ? ": " : ":");
                DumpImpl(oss, v.objVal[i].second, indent, depth + 1);
                if (i + 1 < v.objVal.size()) oss << ',';
                if (indent > 0) oss << '\n';
            }
            writeIndent(depth);
            oss << '}';
        }
        break;
    }
}

} // namespace

const JsonValue* JsonValue::Find(const std::string& key) const {
    if (type != Type::Object) return nullptr;
    for (const auto& kv : objVal) {
        if (kv.first == key) return &kv.second;
    }
    return nullptr;
}

JsonValue* JsonValue::FindMutable(const std::string& key) {
    if (type != Type::Object) return nullptr;
    for (auto& kv : objVal) {
        if (kv.first == key) return &kv.second;
    }
    return nullptr;
}

void JsonValue::Set(const std::string& key, JsonValue val) {
    if (type != Type::Object) {
        type = Type::Object;
        objVal.clear();
    }
    if (auto* existing = FindMutable(key)) {
        *existing = std::move(val);
    } else {
        objVal.emplace_back(key, std::move(val));
    }
}

std::string JsonValue::GetString(const std::string& key, const std::string& def) const {
    const JsonValue* v = Find(key);
    return (v && v->IsString()) ? v->strVal : def;
}

bool JsonValue::GetBool(const std::string& key, bool def) const {
    const JsonValue* v = Find(key);
    return (v && v->IsBool()) ? v->boolVal : def;
}

int64_t JsonValue::GetInt(const std::string& key, int64_t def) const {
    const JsonValue* v = Find(key);
    if (!v) return def;
    if (v->IsInt()) return v->intVal;
    if (v->IsNumber()) return static_cast<int64_t>(v->doubleVal);
    return def;
}

double JsonValue::GetDouble(const std::string& key, double def) const {
    const JsonValue* v = Find(key);
    if (!v) return def;
    if (v->IsInt()) return static_cast<double>(v->intVal);
    if (v->IsNumber()) return v->doubleVal;
    return def;
}

bool ParseJson(const std::string& text, JsonValue& outValue, std::string& errorOut) {
    Parser p(text);
    return p.ParseRoot(outValue, errorOut);
}

std::string DumpJson(const JsonValue& value, int indent) {
    std::ostringstream oss;
    DumpImpl(oss, value, indent, 0);
    if (indent > 0) oss << '\n';
    return oss.str();
}
