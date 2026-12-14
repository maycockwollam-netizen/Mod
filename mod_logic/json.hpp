// json.hpp — JSON value tối giản (stdlib-only, C++20).
//
// Mục đích: cho phép spawner.hpp (thuần lõi) đọc mảng JSON {objects, triggers}
// từ backend mà KHÔNG cần Geode/matjson. Khi chạy trong mod thật, ai_client.cpp
// chuyển matjson::Value -> gd_json::Value qua `gd_json::from_matjson` khi mod
// được build với Geode. Không dùng bất kỳ dependency ngoài stdlib.

#pragma once

#include <cassert>
#include <cmath>
#include <cstdint>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace gd_json {

class JsonError : public std::runtime_error {
public:
    explicit JsonError(const std::string& msg) : std::runtime_error(msg) {}
};

// Khai báo trước để Value::dump gọi được (định nghĩa nằm sau class).
class Value;
inline void dump_into(const Value& v, std::string& out, bool pretty, int depth);

// Node JSON. Object được giữ THỨ TỰ (vector<pair>) để round-trip ổn định.
class Value {
public:
    using Array = std::vector<Value>;
    using Object = std::vector<std::pair<std::string, Value>>;

    enum class Kind { Null, Bool, Number, String, Array, Object };

    Value() : _v(nullptr) {}
    Value(std::nullptr_t) : _v(nullptr) {}
    Value(bool b) : _v(b) {}
    Value(int n) : _v(static_cast<double>(n)) {}
    Value(double d) : _v(d) {}
    Value(const char* s) : _v(std::string(s)) {}
    Value(std::string s) : _v(std::move(s)) {}
    Value(Array a) : _v(std::move(a)) {}
    Value(Object o) : _v(std::move(o)) {}

    Kind kind() const {
        switch (_v.index()) {
            case 0: return Kind::Null;
            case 1: return Kind::Bool;
            case 2: return Kind::Number;
            case 3: return Kind::String;
            case 4: return Kind::Array;
            default: return Kind::Object;
        }
    }

    bool is_null() const { return kind() == Kind::Null; }
    bool is_bool() const { return kind() == Kind::Bool; }
    bool is_number() const { return kind() == Kind::Number; }
    bool is_string() const { return kind() == Kind::String; }
    bool is_array() const { return kind() == Kind::Array; }
    bool is_object() const { return kind() == Kind::Object; }

    bool as_bool() const { return std::get<bool>(_v); }
    double as_number() const { return std::get<double>(_v); }
    int64_t as_int() const { return static_cast<int64_t>(std::get<double>(_v)); }
    const std::string& as_string() const { return std::get<std::string>(_v); }

    const Array& array() const { return std::get<Array>(_v); }
    Array& array() { return std::get<Array>(_v); }
    const Object& object() const { return std::get<Object>(_v); }
    Object& object() { return std::get<Object>(_v); }

    // Truy cập object theo khoá; trả nullptr khi thiếu.
    const Value* find(std::string_view key) const {
        for (auto& [k, v] : std::get<Object>(_v)) {
            if (k == key) return &v;
        }
        return nullptr;
    }

    // Lấy theo khoá, lỗi khi thiếu / sai kiểu.
    const Value& at(std::string_view key) const {
        if (const Value* v = find(key)) return *v;
        throw JsonError("thiếu khoá: " + std::string(key));
    }

    const Value& at(std::size_t index) const {
        return std::get<Array>(_v).at(index);
    }

    // fetch hữu ích: trả default khi thiếu khoá.
    double number_or(std::string_view key, double fallback) const {
        const Value* v = find(key);
        if (v && v->is_number()) return v->as_number();
        return fallback;
    }
    std::string string_or(std::string_view key, std::string fallback = {}) const {
        const Value* v = find(key);
        if (v && v->is_string()) return v->as_string();
        return fallback;
    }
    int64_t int_or(std::string_view key, int64_t fallback) const {
        const Value* v = find(key);
        if (v && v->is_number()) return v->as_int();
        return fallback;
    }

    // ----------------------------------------------------------------
    // Parse & serialize
    // ----------------------------------------------------------------
    static Value parse(std::string_view text);

    std::string dump(bool pretty = false) const;

private:
    std::variant<std::nullptr_t, bool, double, std::string, Array, Object> _v;
};

// ------------------------------------------------------------------------- //
// Parser (đệ quy xuống, không backtracking — tựa-ish JSON)
// ------------------------------------------------------------------------- //
namespace detail {

struct Parser {
    std::string_view s;
    std::size_t i = 0;

    void skip_ws() {
        while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r')) ++i;
    }

    [[noreturn]] void fail(const std::string& msg) const {
        throw JsonError("JSON lỗi tại vị trí " + std::to_string(i) + ": " + msg);
    }

    char peek() {
        skip_ws();
        if (i >= s.size()) fail("hết input");
        return s[i];
    }

    void expect(char c) {
        skip_ws();
        if (i >= s.size() || s[i] != c) {
            fail(std::string("kỳ vọng '") + c + "'");
        }
        ++i;
    }

    Value parse_value() {
        switch (peek()) {
            case '{': return parse_object();
            case '[': return parse_array();
            case '"': return Value(parse_string());
            case 't': return parse_keyword("true", true);
            case 'f': return parse_keyword("false", false);
            case 'n': return parse_keyword("null", {});
            default: return parse_number();
        }
    }

    Value parse_keyword(const char* word, Value val) {
        for (const char* p = word; *p; ++p) {
            if (i >= s.size() || s[i] != *p) fail("keyword sai");
            ++i;
        }
        return val;
    }

    Value parse_object() {
        expect('{');
        Value::Object obj;
        skip_ws();
        if (i < s.size() && s[i] == '}') { ++i; return Value(std::move(obj)); }
        while (true) {
            std::string key = parse_string();
            expect(':');
            obj.emplace_back(std::move(key), parse_value());
            skip_ws();
            if (i >= s.size()) fail("object chưa đóng");
            if (s[i] == ',') { ++i; continue; }
            if (s[i] == '}') { ++i; break; }
            fail("object sai cú pháp");
        }
        return Value(std::move(obj));
    }

    Value parse_array() {
        expect('[');
        Value::Array arr;
        skip_ws();
        if (i < s.size() && s[i] == ']') { ++i; return Value(std::move(arr)); }
        while (true) {
            arr.push_back(parse_value());
            skip_ws();
            if (i >= s.size()) fail("array chưa đóng");
            if (s[i] == ',') { ++i; continue; }
            if (s[i] == ']') { ++i; break; }
            fail("array sai cú pháp");
        }
        return Value(std::move(arr));
    }

    std::string parse_string() {
        skip_ws();
        if (i >= s.size() || s[i] != '"') fail("kỳ vọng chuỗi");
        ++i;
        std::string out;
        while (i < s.size()) {
            char c = s[i++];
            if (c == '"') return out;
            if (c == '\\') {
                if (i >= s.size()) break;
                char e = s[i++];
                switch (e) {
                    case '"': out += '"'; break;
                    case '\\': out += '\\'; break;
                    case '/': out += '/'; break;
                    case 'b': out += '\b'; break;
                    case 'f': out += '\f'; break;
                    case 'n': out += '\n'; break;
                    case 'r': out += '\r'; break;
                    case 't': out += '\t'; break;
                    case 'u': {
                        if (i + 4 > s.size()) fail("unicode ngắn");
                        unsigned code = 0;
                        for (int k = 0; k < 4; ++k) {
                            char h = s[i++];
                            code <<= 4;
                            if (h >= '0' && h <= '9') code |= h - '0';
                            else if (h >= 'a' && h <= 'f') code |= h - 'a' + 10;
                            else if (h >= 'A' && h <= 'F') code |= h - 'A' + 10;
                            else fail("unicode sai");
                        }
                        // UTF-8 encode (bỏ qua surrogate pair chi tiết — đủ cho use-case)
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
                    default: fail("escape sai");
                }
            } else {
                out += c;
            }
        }
        fail("chuỗi chưa đóng");
    }

    Value parse_number() {
        skip_ws();
        std::size_t start = i;
        if (i < s.size() && (s[i] == '-' || s[i] == '+')) {
            ++i;
        }
        bool any_digit = false;
        while (i < s.size() && s[i] >= '0' && s[i] <= '9') { ++i; any_digit = true; }
        if (i < s.size() && s[i] == '.') {
            ++i;
            while (i < s.size() && s[i] >= '0' && s[i] <= '9') ++i;
        }
        if (i < s.size() && (s[i] == 'e' || s[i] == 'E')) {
            ++i;
            if (i < s.size() && (s[i] == '-' || s[i] == '+')) ++i;
            while (i < s.size() && s[i] >= '0' && s[i] <= '9') ++i;
        }
        if (!any_digit) fail("số sai");
        // substring đã gồm cả dấu, stod tự xử lý
        double v = std::stod(std::string(s.substr(start, i - start)));
        return Value(v);
    }
};

}  // namespace detail

inline Value Value::parse(std::string_view text) {
    detail::Parser p{text, 0};
    Value v = p.parse_value();
    p.skip_ws();
    if (p.i != text.size()) throw JsonError("dư ký tự sau khi parse xong JSON");
    return v;
}

inline std::string Value::dump(bool pretty) const {
    std::string out;
    dump_into(*this, out, pretty, 0);
    return out;
}

namespace detail {
inline void write_escaped(std::string& out, const std::string& s) {
    out += '"';
    for (char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            default:
                if (static_cast<unsigned char>(c) < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof buf, "\\u%04x", c);
                    out += buf;
                } else {
                    out += c;
                }
        }
    }
    out += '"';
}
}  // namespace detail

inline void dump_into(const Value& v, std::string& out, bool pretty, int depth) {
    std::string indent(depth * 2, ' ');
    switch (v.kind()) {
        case Value::Kind::Null: out += "null"; break;
        case Value::Kind::Bool: out += v.as_bool() ? "true" : "false"; break;
        case Value::Kind::Number: {
            double d = v.as_number();
            if (std::floor(d) == d && std::abs(d) < 1e15) {
                out += std::to_string(static_cast<int64_t>(d));
            } else {
                out += std::to_string(d);
            }
            break;
        }
        case Value::Kind::String:
            detail::write_escaped(out, v.as_string());
            break;
        case Value::Kind::Array: {
            const auto& arr = v.array();
            if (arr.empty()) { out += "[]"; break; }
            out += '[';
            for (std::size_t k = 0; k < arr.size(); ++k) {
                if (k) out += ',';
                if (pretty) out += '\n' + indent + "  ";
                dump_into(arr[k], out, pretty, depth + 1);
            }
            if (pretty) out += '\n' + indent;
            out += ']';
            break;
        }
        case Value::Kind::Object: {
            const auto& obj = v.object();
            if (obj.empty()) { out += "{}"; break; }
            out += '{';
            for (std::size_t k = 0; k < obj.size(); ++k) {
                if (k) out += ',';
                if (pretty) out += '\n' + indent + "  ";
                detail::write_escaped(out, obj[k].first);
                out += ':';
                if (pretty) out += ' ';
                dump_into(obj[k].second, out, pretty, depth + 1);
            }
            if (pretty) out += '\n' + indent;
            out += '}';
            break;
        }
    }
}

// ------------------------------------------------------------------------- //
// Cầu nối matjson (chỉ dùng khi build trong mod Geode thật)
// ------------------------------------------------------------------------- //
#ifdef __has_include
#if __has_include(<matjson.hpp>)
#include <matjson.hpp>
inline Value from_matjson(const matjson::Value& m) {
    using namespace matjson;
    switch (m.getType()) {
        case Type::Null: return Value(nullptr);
        case Type::Bool: return Value(m.asBool());
        case Type::Number: return Value(m.asDouble());
        case Type::String: return Value(m.asString());
        case Type::Array: {
            Value::Array arr;
            for (const auto& e : m.asArray()) arr.push_back(from_matjson(e));
            return Value(std::move(arr));
        }
        case Type::Object: {
            Value::Object obj;
            for (const auto& [k, v] : m.asObject()) obj.emplace_back(k, from_matjson(v));
            return Value(std::move(obj));
        }
        default: return Value(nullptr);
    }
}
#endif
#endif

}  // namespace gd_json