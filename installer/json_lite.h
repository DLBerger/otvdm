#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

struct JsonValue {
    enum class Type {
        Null,
        Bool,
        Int,
        Double,
        String,
        Array,
        Object
    };

    using Array = std::vector<JsonValue>;
    using Object = std::vector<std::pair<std::string, JsonValue>>;

    Type type = Type::Null;
    bool boolVal = false;
    int64_t intVal = 0;
    double doubleVal = 0.0;
    std::string strVal;
    Array arrVal;
    Object objVal;

    JsonValue() = default;
    static JsonValue MakeNull() { return JsonValue{}; }
    static JsonValue MakeBool(bool b) { JsonValue v; v.type = Type::Bool; v.boolVal = b; return v; }
    static JsonValue MakeInt(int64_t i) { JsonValue v; v.type = Type::Int; v.intVal = i; v.doubleVal = static_cast<double>(i); return v; }
    static JsonValue MakeDouble(double d) { JsonValue v; v.type = Type::Double; v.doubleVal = d; return v; }
    static JsonValue MakeString(std::string s) { JsonValue v; v.type = Type::String; v.strVal = std::move(s); return v; }
    static JsonValue MakeArray(Array a = {}) { JsonValue v; v.type = Type::Array; v.arrVal = std::move(a); return v; }
    static JsonValue MakeObject(Object o = {}) { JsonValue v; v.type = Type::Object; v.objVal = std::move(o); return v; }

    bool IsNull() const { return type == Type::Null; }
    bool IsBool() const { return type == Type::Bool; }
    bool IsInt() const { return type == Type::Int; }
    bool IsNumber() const { return type == Type::Int || type == Type::Double; }
    bool IsString() const { return type == Type::String; }
    bool IsArray() const { return type == Type::Array; }
    bool IsObject() const { return type == Type::Object; }

    const JsonValue* Find(const std::string& key) const;
    JsonValue* FindMutable(const std::string& key);
    void Set(const std::string& key, JsonValue val);

    std::string GetString(const std::string& key, const std::string& def = "") const;
    bool GetBool(const std::string& key, bool def = false) const;
    int64_t GetInt(const std::string& key, int64_t def = 0) const;
    double GetDouble(const std::string& key, double def = 0.0) const;
};

bool ParseJson(const std::string& text, JsonValue& outValue, std::string& errorOut);
std::string DumpJson(const JsonValue& value, int indent = 2);
