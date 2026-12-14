// Minimal JSON value, writer and parser for seed files. Header-only, no dependencies.
#pragma once
#include <cmath>
#include <cstdio>
#include <cctype>
#include <clocale>
#include <cstdlib>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace keimling::json {

class Value {
public:
    enum class Type { Null, Bool, Number, String, Array, Object };

    Value() = default;
    Value(bool b) : type_(Type::Bool), bool_(b) {}
    Value(double d) : type_(Type::Number), num_(d) {}
    Value(int i) : type_(Type::Number), num_(i) {}
    Value(const char* s) : type_(Type::String), str_(s) {}
    Value(std::string s) : type_(Type::String), str_(std::move(s)) {}

    static Value array() { Value v; v.type_ = Type::Array; return v; }
    static Value object() { Value v; v.type_ = Type::Object; return v; }

    Type type() const { return type_; }
    bool isNumber() const { return type_ == Type::Number; }
    bool isString() const { return type_ == Type::String; }
    bool isArray() const { return type_ == Type::Array; }
    bool isObject() const { return type_ == Type::Object; }
    bool isBool() const { return type_ == Type::Bool; }

    double asNumber(double fallback = 0.0) const { return isNumber() ? num_ : fallback; }
    bool asBool(bool fallback = false) const { return isBool() ? bool_ : fallback; }
    const std::string& asString() const { return str_; }

    // Array
    void push(Value v) { arr_.push_back(std::move(v)); }
    const std::vector<Value>& items() const { return arr_; }

    // Object (keys kept sorted for stable, diff-friendly files)
    Value& operator[](const std::string& key) { return obj_[key]; }
    const Value* find(const std::string& key) const;
    const std::map<std::string, Value>& members() const { return obj_; }

    std::string dump(int indent = 2) const;

private:
    void dumpTo(std::string& out, int indent, int depth) const;

    Type type_ = Type::Null;
    bool bool_ = false;
    double num_ = 0.0;
    std::string str_;
    std::vector<Value> arr_;
    std::map<std::string, Value> obj_;
};

// Returns std::nullopt on malformed input; error receives a short reason.



inline const Value* Value::find(const std::string& key) const {
    if (type_ != Type::Object) return nullptr;
    auto it = obj_.find(key);
    return it == obj_.end() ? nullptr : &it->second;
}

inline void escapeTo(std::string& out, const std::string& s) {
    out += '"';
    for (char ch : s) {
        const auto c = static_cast<unsigned char>(ch);
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) { char buf[8]; std::snprintf(buf, sizeof buf, "\\u%04x", c); out += buf; }
                else out += static_cast<char>(c);
        }
    }
    out += '"';
}

inline void newline(std::string& out, int indent, int depth) {
    if (indent <= 0) return;
    out += '\n';
    out.append(static_cast<size_t>(indent * depth), ' ');
}

inline void Value::dumpTo(std::string& out, int indent, int depth) const {
    switch (type_) {
        case Type::Null: out += "null"; break;
        case Type::Bool: out += bool_ ? "true" : "false"; break;
        case Type::Number: {
            if (!std::isfinite(num_)) { out += "0"; break; }
            char buf[32];
            if (num_ == std::floor(num_) && std::fabs(num_) < 1e15) std::snprintf(buf, sizeof buf, "%.0f", num_);
            else std::snprintf(buf, sizeof buf, "%.9g", num_);
            // snprintf follows the C locale; a German locale would write "0,5".
            for (char* c = buf; *c; ++c) if (*c == ',') *c = '.';
            out += buf;
            break;
        }
        case Type::String: escapeTo(out, str_); break;
        case Type::Array: {
            out += '[';
            bool first = true;
            for (const auto& v : arr_) {
                if (!first) out += ',';
                first = false;
                newline(out, indent, depth + 1);
                v.dumpTo(out, indent, depth + 1);
            }
            if (!arr_.empty()) newline(out, indent, depth);
            out += ']';
            break;
        }
        case Type::Object: {
            out += '{';
            bool first = true;
            for (const auto& [k, v] : obj_) {
                if (!first) out += ',';
                first = false;
                newline(out, indent, depth + 1);
                escapeTo(out, k);
                out += indent > 0 ? ": " : ":";
                v.dumpTo(out, indent, depth + 1);
            }
            if (!obj_.empty()) newline(out, indent, depth);
            out += '}';
            break;
        }
    }
}

inline std::string Value::dump(int indent) const {
    std::string out;
    dumpTo(out, indent, 0);
    return out;
}

namespace detail {
struct Parser {
    explicit Parser(const std::string& text) : s(text) {}
    const std::string& s;
    size_t i = 0;
    std::string err;
    int depth = 0;

    void ws() { while (i < s.size() && (s[i] == ' ' || s[i] == '\n' || s[i] == '\r' || s[i] == '\t')) ++i; }
    bool fail(const char* m) { if (err.empty()) err = std::string(m) + " at " + std::to_string(i); return false; }
    bool lit(const char* w) {
        size_t n = std::char_traits<char>::length(w);
        if (s.compare(i, n, w) != 0) return fail("bad literal");
        i += n; return true;
    }

    static void utf8(std::string& out, unsigned cp) {
        if (cp < 0x80) out += char(cp);
        else if (cp < 0x800) { out += char(0xC0 | (cp >> 6)); out += char(0x80 | (cp & 0x3F)); }
        else if (cp < 0x10000) { out += char(0xE0 | (cp >> 12)); out += char(0x80 | ((cp >> 6) & 0x3F)); out += char(0x80 | (cp & 0x3F)); }
        else { out += char(0xF0 | (cp >> 18)); out += char(0x80 | ((cp >> 12) & 0x3F)); out += char(0x80 | ((cp >> 6) & 0x3F)); out += char(0x80 | (cp & 0x3F)); }
    }

    bool hex4(unsigned& v) {
        if (i + 4 > s.size()) return fail("short \\u");
        v = 0;
        for (int k = 0; k < 4; ++k) {
            char c = s[i++]; v <<= 4;
            if (c >= '0' && c <= '9') v |= unsigned(c - '0');
            else if (c >= 'a' && c <= 'f') v |= unsigned(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v |= unsigned(c - 'A' + 10);
            else return fail("bad hex");
        }
        return true;
    }

    bool str(std::string& out) {
        if (s[i] != '"') return fail("expected string");
        ++i;
        while (i < s.size()) {
            char c = s[i++];
            if (c == '"') return true;
            if (c != '\\') { out += c; continue; }
            if (i >= s.size()) break;
            char e = s[i++];
            switch (e) {
                case '"': out += '"'; break; case '\\': out += '\\'; break; case '/': out += '/'; break;
                case 'b': out += '\b'; break; case 'f': out += '\f'; break; case 'n': out += '\n'; break;
                case 'r': out += '\r'; break; case 't': out += '\t'; break;
                case 'u': {
                    unsigned cp = 0; if (!hex4(cp)) return false;
                    if (cp >= 0xD800 && cp < 0xDC00 && i + 1 < s.size() && s[i] == '\\' && s[i + 1] == 'u') {
                        i += 2; unsigned lo = 0; if (!hex4(lo)) return false;
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                    }
                    utf8(out, cp); break;
                }
                default: return fail("bad escape");
            }
        }
        return fail("unterminated string");
    }

    bool value(Value& v) {
        if (++depth > 64) return fail("too deep");
        ws();
        if (i >= s.size()) return fail("unexpected end");
        char c = s[i];
        bool ok = true;
        if (c == '{') {
            v = Value::object(); ++i; ws();
            if (i < s.size() && s[i] == '}') { ++i; }
            else for (;;) {
                ws(); std::string k;
                if (i >= s.size() || !str(k)) { ok = fail("expected key"); break; }
                ws(); if (i >= s.size() || s[i] != ':') { ok = fail("expected :"); break; } ++i;
                if (!value(v[k])) { ok = false; break; }
                ws(); if (i < s.size() && s[i] == ',') { ++i; continue; }
                if (i < s.size() && s[i] == '}') { ++i; break; }
                ok = fail("expected , or }"); break;
            }
        } else if (c == '[') {
            v = Value::array(); ++i; ws();
            if (i < s.size() && s[i] == ']') { ++i; }
            else for (;;) {
                Value item; if (!value(item)) { ok = false; break; }
                v.push(std::move(item));
                ws(); if (i < s.size() && s[i] == ',') { ++i; continue; }
                if (i < s.size() && s[i] == ']') { ++i; break; }
                ok = fail("expected , or ]"); break;
            }
        } else if (c == '"') { std::string t; ok = str(t); v = Value(std::move(t)); }
        else if (c == 't') { ok = lit("true"); v = Value(true); }
        else if (c == 'f') { ok = lit("false"); v = Value(false); }
        else if (c == 'n') { ok = lit("null"); v = Value(); }
        else {
            // strtod follows the C locale, so swap '.' for the locale's decimal point.
            size_t start = i;
            while (i < s.size() && (std::isdigit(static_cast<unsigned char>(s[i])) || s[i] == '-' || s[i] == '+' ||
                                    s[i] == '.' || s[i] == 'e' || s[i] == 'E')) ++i;
            std::string num = s.substr(start, i - start);
            const char* dp = std::localeconv()->decimal_point;
            if (dp && dp[0] && dp[0] != '.') for (char& ch : num) if (ch == '.') ch = dp[0];
            char* end = nullptr;
            double d = num.empty() ? 0.0 : std::strtod(num.c_str(), &end);
            if (num.empty() || end != num.c_str() + num.size()) ok = fail("bad value");
            else v = Value(d);
        }
        --depth;
        return ok;
    }
};
} // namespace detail

inline std::optional<Value> parse(const std::string& text, std::string* error = nullptr) {
    detail::Parser p(text);
    Value v;
    bool ok = p.value(v);
    if (ok) { p.ws(); if (p.i != text.size()) ok = p.fail("trailing data"); }
    if (!ok) { if (error) *error = p.err; return std::nullopt; }
    return v;
}

} // namespace keimling::json
