#pragma once

#include <cstdint>
#include <initializer_list>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// A small JSON value for the language protocol. Objects keep insertion order
// and are searched linearly: protocol objects have few keys.
namespace stc::json {

struct Value {
    enum Type : uint8_t { Null, Bool, Number, String, Array, Object };

    Type type = Null;
    bool b = false;
    double n = 0;
    std::string s;
    std::vector<Value> a;
    std::vector<std::pair<std::string, Value>> o;

    Value() = default;
    Value(std::nullptr_t) {}
    Value(bool v) : type(Bool), b(v) {}
    Value(int v) : type(Number), n(v) {}
    Value(int64_t v) : type(Number), n(static_cast<double>(v)) {}
    Value(uint64_t v) : type(Number), n(static_cast<double>(v)) {}
    Value(double v) : type(Number), n(v) {}
    Value(const char *v) : type(String), s(v) {}
    Value(std::string v) : type(String), s(std::move(v)) {}
    Value(std::string_view v) : type(String), s(v) {}

    static Value object() {
        Value v;
        v.type = Object;
        return v;
    }
    static Value array() {
        Value v;
        v.type = Array;
        return v;
    }
    // {{"key", value}, ...}
    static Value object(std::initializer_list<std::pair<const char *, Value>> items);

    bool is_null() const { return type == Null; }
    bool is_object() const { return type == Object; }
    bool is_array() const { return type == Array; }
    bool is_string() const { return type == String; }
    bool is_number() const { return type == Number; }
    bool is_bool() const { return type == Bool; }

    // Missing keys and indexes return a shared null value.
    const Value &operator[](std::string_view key) const;
    const Value &operator[](size_t index) const;
    const Value &operator[](int index) const { return (*this)[static_cast<size_t>(index)]; }
    Value *find(std::string_view key);
    bool has(std::string_view key) const;
    size_t size() const { return type == Array ? a.size() : type == Object ? o.size() : 0; }

    int64_t integer(int64_t fallback = 0) const { return type == Number ? static_cast<int64_t>(n) : fallback; }
    double number(double fallback = 0) const { return type == Number ? n : fallback; }
    bool boolean(bool fallback = false) const { return type == Bool ? b : fallback; }
    const std::string &str() const;  // Empty unless a string.
    bool truthy() const { return type == Bool ? b : type != Null; }

    // Builders.
    Value &set(std::string key, Value value);  // Replaces an existing key.
    Value &push(Value value);
};

bool parse(std::string_view text, Value &out, std::string *error = nullptr);
void write(const Value &value, std::string &out);
std::string write(const Value &value);

}  // namespace stc::json
