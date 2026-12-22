#include "tools/json.hpp"

#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace stc::json {
namespace {

const Value null_value;
const std::string empty_string;

struct Parser {
    const char *p, *end;
    std::string error;
    int depth = 0;

    bool fail(const char *what) {
        if (error.empty()) error = what;
        return false;
    }
    void space() {
        while (p < end && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) ++p;
    }
    bool literal(const char *word, size_t length) {
        if (static_cast<size_t>(end - p) < length || std::memcmp(p, word, length) != 0) return fail("bad literal");
        p += length;
        return true;
    }
    static int hex(char c) {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    }
    bool code_unit(unsigned &out) {
        if (end - p < 4) return fail("short \\u escape");
        out = 0;
        for (int i = 0; i < 4; ++i) {
            const int h = hex(p[i]);
            if (h < 0) return fail("bad \\u escape");
            out = out * 16 + static_cast<unsigned>(h);
        }
        p += 4;
        return true;
    }
    static void utf8(unsigned c, std::string &out) {
        if (c < 0x80) {
            out += static_cast<char>(c);
        } else if (c < 0x800) {
            out += static_cast<char>(0xc0 | (c >> 6));
            out += static_cast<char>(0x80 | (c & 0x3f));
        } else if (c < 0x10000) {
            out += static_cast<char>(0xe0 | (c >> 12));
            out += static_cast<char>(0x80 | ((c >> 6) & 0x3f));
            out += static_cast<char>(0x80 | (c & 0x3f));
        } else {
            out += static_cast<char>(0xf0 | (c >> 18));
            out += static_cast<char>(0x80 | ((c >> 12) & 0x3f));
            out += static_cast<char>(0x80 | ((c >> 6) & 0x3f));
            out += static_cast<char>(0x80 | (c & 0x3f));
        }
    }
    bool string(std::string &out) {
        ++p;  // Opening quote.
        for (;;) {
            const char *run = p;
            while (p < end && *p != '"' && *p != '\\' && static_cast<unsigned char>(*p) >= 0x20) ++p;
            out.append(run, p);
            if (p >= end) return fail("unterminated string");
            if (*p == '"') {
                ++p;
                return true;
            }
            if (*p != '\\') return fail("control character in string");
            if (++p >= end) return fail("unterminated escape");
            const char c = *p++;
            switch (c) {
            case '"': out += '"'; break;
            case '\\': out += '\\'; break;
            case '/': out += '/'; break;
            case 'b': out += '\b'; break;
            case 'f': out += '\f'; break;
            case 'n': out += '\n'; break;
            case 'r': out += '\r'; break;
            case 't': out += '\t'; break;
            case 'u': {
                unsigned unit = 0;
                if (!code_unit(unit)) return false;
                if (unit >= 0xd800 && unit < 0xdc00 && end - p >= 6 && p[0] == '\\' && p[1] == 'u') {
                    const char *save = p;
                    p += 2;
                    unsigned low = 0;
                    if (!code_unit(low)) return false;
                    if (low >= 0xdc00 && low < 0xe000) {
                        unit = 0x10000 + ((unit - 0xd800) << 10) + (low - 0xdc00);
                    } else {
                        p = save;
                        unit = 0xfffd;
                    }
                } else if (unit >= 0xd800 && unit < 0xe000) {
                    unit = 0xfffd;  // Unpaired surrogate.
                }
                utf8(unit, out);
                break;
            }
            default:
                return fail("bad escape");
            }
        }
    }
    bool value(Value &v) {
        space();
        if (p >= end) return fail("unexpected end");
        switch (*p) {
        case '{': {
            if (++depth > 512) return fail("nested too deeply");
            ++p;
            v.type = Value::Object;
            space();
            if (p < end && *p == '}') {
                ++p;
                --depth;
                return true;
            }
            for (;;) {
                space();
                if (p >= end || *p != '"') return fail("expected key");
                std::string key;
                if (!string(key)) return false;
                space();
                if (p >= end || *p != ':') return fail("expected ':'");
                ++p;
                v.o.emplace_back(std::move(key), Value{});
                if (!value(v.o.back().second)) return false;
                space();
                if (p < end && *p == ',') {
                    ++p;
                    continue;
                }
                if (p < end && *p == '}') {
                    ++p;
                    --depth;
                    return true;
                }
                return fail("expected ',' or '}'");
            }
        }
        case '[': {
            if (++depth > 512) return fail("nested too deeply");
            ++p;
            v.type = Value::Array;
            space();
            if (p < end && *p == ']') {
                ++p;
                --depth;
                return true;
            }
            for (;;) {
                v.a.emplace_back();
                if (!value(v.a.back())) return false;
                space();
                if (p < end && *p == ',') {
                    ++p;
                    continue;
                }
                if (p < end && *p == ']') {
                    ++p;
                    --depth;
                    return true;
                }
                return fail("expected ',' or ']'");
            }
        }
        case '"':
            v.type = Value::String;
            return string(v.s);
        case 't':
            v.type = Value::Bool;
            v.b = true;
            return literal("true", 4);
        case 'f':
            v.type = Value::Bool;
            return literal("false", 5);
        case 'n':
            return literal("null", 4);
        default: {
            v.type = Value::Number;
            const char *start = p;
            if (p < end && *p == '-') ++p;
            const auto [next, ec] = std::from_chars(p, end, v.n);
            if (ec != std::errc() || next == p) return fail("bad number");
            if (*start == '-') v.n = -v.n;
            p = next;
            return true;
        }
        }
    }
};

void quote(const std::string &s, std::string &out) {
    out += '"';
    const char *p = s.data(), *end = p + s.size();
    while (p < end) {
        const char *run = p;
        while (p < end && *p != '"' && *p != '\\' && static_cast<unsigned char>(*p) >= 0x20) ++p;
        out.append(run, p);
        if (p >= end) break;
        const char c = *p++;
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        default: {
            char buf[8];
            std::snprintf(buf, sizeof buf, "\\u%04x", static_cast<unsigned char>(c));
            out += buf;
        }
        }
    }
    out += '"';
}

}  // namespace

Value Value::object(std::initializer_list<std::pair<const char *, Value>> items) {
    Value v = object();
    v.o.reserve(items.size());
    for (const auto &[key, value] : items) v.o.emplace_back(key, value);
    return v;
}

const Value &Value::operator[](std::string_view key) const {
    if (type == Object)
        for (const auto &[k, v] : o)
            if (k == key) return v;
    return null_value;
}

const Value &Value::operator[](size_t index) const {
    return type == Array && index < a.size() ? a[index] : null_value;
}

Value *Value::find(std::string_view key) {
    if (type == Object)
        for (auto &[k, v] : o)
            if (k == key) return &v;
    return nullptr;
}

bool Value::has(std::string_view key) const {
    if (type == Object)
        for (const auto &item : o)
            if (item.first == key) return true;
    return false;
}

const std::string &Value::str() const {
    return type == String ? s : empty_string;
}

Value &Value::set(std::string key, Value value) {
    if (type != Object) *this = object();
    if (Value *existing = find(key)) {
        *existing = std::move(value);
        return *existing;
    }
    o.emplace_back(std::move(key), std::move(value));
    return o.back().second;
}

Value &Value::push(Value value) {
    if (type != Array) *this = array();
    a.push_back(std::move(value));
    return a.back();
}

bool parse(std::string_view text, Value &out, std::string *error) {
    Parser parser{text.data(), text.data() + text.size(), {}};
    out = Value{};
    bool ok = parser.value(out);
    if (ok) {
        parser.space();
        if (parser.p != parser.end) ok = parser.fail("trailing characters");
    }
    if (!ok && error) *error = parser.error;
    return ok;
}

void write(const Value &v, std::string &out) {
    switch (v.type) {
    case Value::Null: out += "null"; break;
    case Value::Bool: out += v.b ? "true" : "false"; break;
    case Value::Number: {
        char buf[32];
        if (std::isfinite(v.n) && v.n == std::trunc(v.n) && std::fabs(v.n) < 9007199254740992.0) {
            const auto [end, ec] = std::to_chars(buf, buf + sizeof buf, static_cast<int64_t>(v.n));
            out.append(buf, end);
        } else if (std::isfinite(v.n)) {
            const auto [end, ec] = std::to_chars(buf, buf + sizeof buf, v.n);
            out.append(buf, end);
        } else {
            out += "null";
        }
        break;
    }
    case Value::String: quote(v.s, out); break;
    case Value::Array:
        out += '[';
        for (size_t i = 0; i < v.a.size(); ++i) {
            if (i) out += ',';
            write(v.a[i], out);
        }
        out += ']';
        break;
    case Value::Object:
        out += '{';
        for (size_t i = 0; i < v.o.size(); ++i) {
            if (i) out += ',';
            quote(v.o[i].first, out);
            out += ':';
            write(v.o[i].second, out);
        }
        out += '}';
        break;
    }
}

std::string write(const Value &value) {
    std::string out;
    write(value, out);
    return out;
}

}  // namespace stc::json
