#pragma once

// A deliberately small JSON value, parser and writer, used only by the web UI
// server. It is not a general-purpose library: it covers what the dashboard
// exchanges with the engine -- flat objects of strings, numbers, booleans and
// arrays -- and nothing exotic. Keeping it in-tree means the web app adds no
// third-party dependency to a project that otherwise has none.

#include <cstdio>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

namespace json {

struct Value;
using Object = std::map<std::string, Value>;
using Array  = std::vector<Value>;

struct Value {
    enum class Type { Null, Bool, Number, String, Array, Object };

    Type        type = Type::Null;
    bool        b    = false;
    double      num  = 0.0;
    std::string str;
    Array       arr;
    Object      obj;

    Value() = default;
    Value(bool v) : type(Type::Bool), b(v) {}
    Value(double v) : type(Type::Number), num(v) {}
    Value(int v) : type(Type::Number), num(static_cast<double>(v)) {}
    Value(unsigned v) : type(Type::Number), num(static_cast<double>(v)) {}
    Value(long long v) : type(Type::Number), num(static_cast<double>(v)) {}
    Value(unsigned long long v) : type(Type::Number), num(static_cast<double>(v)) {}
    Value(const char* v) : type(Type::String), str(v) {}
    Value(std::string v) : type(Type::String), str(std::move(v)) {}

    static Value array() { Value v; v.type = Type::Array; return v; }
    static Value object() { Value v; v.type = Type::Object; return v; }

    bool is_null()   const { return type == Type::Null; }
    bool is_object() const { return type == Type::Object; }
    bool is_array()  const { return type == Type::Array; }

    bool has(const std::string& key) const {
        return type == Type::Object && obj.find(key) != obj.end();
    }

    // Missing keys read as a null value, so chained lookups never throw.
    const Value& operator[](const std::string& key) const {
        static const Value null_v;
        if (type != Type::Object) return null_v;
        auto it = obj.find(key);
        return it == obj.end() ? null_v : it->second;
    }

    void set(const std::string& key, Value v) { obj[key] = std::move(v); }
    void push(Value v) { arr.push_back(std::move(v)); }

    std::string as_string() const { return str; }
    double as_number() const { return num; }
    bool   as_bool()   const { return b; }
};

inline std::string escape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s) {
        switch (c) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n";  break;
            case '\r': out += "\\r";  break;
            case '\t': out += "\\t";  break;
            case '\b': out += "\\b";  break;
            case '\f': out += "\\f";  break;
            default:
                if (static_cast<unsigned char>(c) < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", c & 0xff);
                    out += buf;
                } else {
                    out += c;
                }
        }
    }
    return out;
}

inline std::string number_to_string(double d) {
    if (d != d) return "null";                     // NaN
    if (d == 0.0) return "0";
    std::ostringstream os;
    os.precision(17);
    os << d;
    return os.str();
}

inline void dump_to(std::string& out, const Value& v) {
    switch (v.type) {
        case Value::Type::Null: out += "null"; break;
        case Value::Type::Bool: out += v.b ? "true" : "false"; break;
        case Value::Type::Number: out += number_to_string(v.num); break;
        case Value::Type::String: out += '"'; out += escape(v.str); out += '"'; break;
        case Value::Type::Array: {
            out += '[';
            bool first = true;
            for (const auto& e : v.arr) {
                if (!first) out += ',';
                first = false;
                dump_to(out, e);
            }
            out += ']';
            break;
        }
        case Value::Type::Object: {
            out += '{';
            bool first = true;
            for (const auto& kv : v.obj) {
                if (!first) out += ',';
                first = false;
                out += '"'; out += escape(kv.first); out += "\":";
                dump_to(out, kv.second);
            }
            out += '}';
            break;
        }
    }
}

inline std::string dump(const Value& v) {
    std::string out;
    dump_to(out, v);
    return out;
}

// --- Parser --------------------------------------------------------------

namespace detail {

struct Parser {
    const std::string& s;
    size_t i = 0;
    bool   ok = true;

    explicit Parser(const std::string& text) : s(text) {}

    void skip_ws() {
        while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r'))
            ++i;
    }

    bool eof() { skip_ws(); return i >= s.size(); }

    Value parse_value() {
        skip_ws();
        if (i >= s.size()) { ok = false; return Value(); }
        char c = s[i];
        if (c == '{') return parse_object();
        if (c == '[') return parse_array();
        if (c == '"') return Value(parse_string());
        if (c == 't' || c == 'f') return parse_bool();
        if (c == 'n') return parse_null();
        return parse_number();
    }

    Value parse_object() {
        Value v = Value::object();
        ++i;   // '{'
        skip_ws();
        if (i < s.size() && s[i] == '}') { ++i; return v; }
        while (i < s.size()) {
            skip_ws();
            if (i >= s.size() || s[i] != '"') { ok = false; return v; }
            std::string key = parse_string();
            skip_ws();
            if (i >= s.size() || s[i] != ':') { ok = false; return v; }
            ++i;
            v.obj[key] = parse_value();
            skip_ws();
            if (i < s.size() && s[i] == ',') { ++i; continue; }
            if (i < s.size() && s[i] == '}') { ++i; return v; }
            ok = false;
            return v;
        }
        ok = false;
        return v;
    }

    Value parse_array() {
        Value v = Value::array();
        ++i;   // '['
        skip_ws();
        if (i < s.size() && s[i] == ']') { ++i; return v; }
        while (i < s.size()) {
            v.arr.push_back(parse_value());
            skip_ws();
            if (i < s.size() && s[i] == ',') { ++i; continue; }
            if (i < s.size() && s[i] == ']') { ++i; return v; }
            ok = false;
            return v;
        }
        ok = false;
        return v;
    }

    std::string parse_string() {
        std::string out;
        ++i;   // opening quote
        while (i < s.size() && s[i] != '"') {
            char c = s[i++];
            if (c == '\\' && i < s.size()) {
                char e = s[i++];
                switch (e) {
                    case '"':  out += '"';  break;
                    case '\\': out += '\\'; break;
                    case '/':  out += '/';  break;
                    case 'n':  out += '\n'; break;
                    case 't':  out += '\t'; break;
                    case 'r':  out += '\r'; break;
                    case 'b':  out += '\b'; break;
                    case 'f':  out += '\f'; break;
                    case 'u': {
                        if (i + 4 > s.size()) { ok = false; return out; }
                        unsigned code = 0;
                        for (int k = 0; k < 4; ++k) {
                            char h = s[i++];
                            code <<= 4;
                            if (h >= '0' && h <= '9') code |= (h - '0');
                            else if (h >= 'a' && h <= 'f') code |= (h - 'a' + 10);
                            else if (h >= 'A' && h <= 'F') code |= (h - 'A' + 10);
                            else { ok = false; return out; }
                        }
                        if (code < 0x80) {
                            out += static_cast<char>(code);
                        } else if (code < 0x800) {
                            out += static_cast<char>(0xC0 | (code >> 6));
                            out += static_cast<char>(0x80 | (code & 0x3F));
                        } else {
                            out += static_cast<char>(0xE0 | (code >> 12));
                            out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
                            out += static_cast<char>(0x80 | (code & 0x3F));
                        }
                        break;
                    }
                    default: out += e;
                }
            } else {
                out += c;
            }
        }
        if (i >= s.size()) { ok = false; return out; }
        ++i;   // closing quote
        return out;
    }

    Value parse_bool() {
        if (s.compare(i, 4, "true") == 0)  { i += 4; return Value(true); }
        if (s.compare(i, 5, "false") == 0) { i += 5; return Value(false); }
        ok = false;
        return Value();
    }

    Value parse_null() {
        if (s.compare(i, 4, "null") == 0) { i += 4; return Value(); }
        ok = false;
        return Value();
    }

    Value parse_number() {
        size_t start = i;
        if (i < s.size() && (s[i] == '-' || s[i] == '+')) ++i;
        while (i < s.size() && ((s[i] >= '0' && s[i] <= '9') || s[i] == '.' ||
                                s[i] == 'e' || s[i] == 'E' || s[i] == '-' || s[i] == '+'))
            ++i;
        try {
            return Value(std::stod(s.substr(start, i - start)));
        } catch (...) {
            ok = false;
            return Value();
        }
    }
};

}  // namespace detail

inline Value parse(const std::string& text, bool* ok = nullptr) {
    detail::Parser p(text);
    Value v = p.parse_value();
    bool good = p.ok && p.eof();
    if (ok) *ok = good;
    return v;
}

}  // namespace json
