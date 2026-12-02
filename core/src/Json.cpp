#include "ddc/Json.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace ddc::json {

namespace {

const std::string kEmptyString;
const Value::ArrayT kEmptyArray;
const Value::ObjectT kEmptyObject;
const Value kNull;

void AppendUtf8(std::string& out, uint32_t cp) {
    if (cp < 0x80) {
        out += static_cast<char>(cp);
    } else if (cp < 0x800) {
        out += static_cast<char>(0xC0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out += static_cast<char>(0xE0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | (cp >> 18));
        out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
}

struct Parser {
    std::string_view s;
    size_t i = 0;

    [[noreturn]] void Fail(const char* msg) const {
        throw ParseError(std::string(msg) + " at offset " + std::to_string(i));
    }

    void SkipWs() {
        while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r')) ++i;
    }

    void Expect(std::string_view word) {
        if (s.substr(i, word.size()) != word) Fail("invalid literal");
        i += word.size();
    }

    uint32_t Hex4() {
        if (i + 4 > s.size()) Fail("short \\u escape");
        uint32_t v = 0;
        for (int k = 0; k < 4; ++k) {
            char c = s[i++];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= static_cast<uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') v |= static_cast<uint32_t>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v |= static_cast<uint32_t>(c - 'A' + 10);
            else Fail("bad hex digit");
        }
        return v;
    }

    std::string ParseString() {
        ++i;  // opening quote
        std::string out;
        for (;;) {
            if (i >= s.size()) Fail("unterminated string");
            char c = s[i++];
            if (c == '"') break;
            if (c == '\\') {
                if (i >= s.size()) Fail("unterminated escape");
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
                    uint32_t cp = Hex4();
                    if (cp >= 0xD800 && cp <= 0xDBFF) {
                        if (i + 2 > s.size() || s[i] != '\\' || s[i + 1] != 'u') Fail("lone surrogate");
                        i += 2;
                        uint32_t lo = Hex4();
                        if (lo < 0xDC00 || lo > 0xDFFF) Fail("bad surrogate pair");
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                    }
                    AppendUtf8(out, cp);
                    break;
                }
                default: Fail("bad escape");
                }
            } else if (static_cast<unsigned char>(c) < 0x20) {
                Fail("control character in string");
            } else {
                out += c;
            }
        }
        return out;
    }

    Value ParseNumber() {
        size_t start = i;
        if (s[i] == '-') ++i;
        while (i < s.size()) {
            char c = s[i];
            if ((c >= '0' && c <= '9') || c == '.' || c == 'e' || c == 'E' || c == '+' || c == '-') ++i;
            else break;
        }
        std::string tmp(s.substr(start, i - start));
        char* end = nullptr;
        double v = std::strtod(tmp.c_str(), &end);
        if (tmp.empty() || end != tmp.c_str() + tmp.size()) Fail("bad number");
        return Value(v);
    }

    Value ParseValue(int depth) {
        if (depth > 200) Fail("nesting too deep");
        SkipWs();
        if (i >= s.size()) Fail("unexpected end of input");
        char c = s[i];
        if (c == '{') return ParseObject(depth);
        if (c == '[') return ParseArray(depth);
        if (c == '"') return Value(ParseString());
        if (c == 't') { Expect("true"); return Value(true); }
        if (c == 'f') { Expect("false"); return Value(false); }
        if (c == 'n') { Expect("null"); return Value(); }
        if (c == '-' || (c >= '0' && c <= '9')) return ParseNumber();
        Fail("unexpected character");
    }

    Value ParseArray(int depth) {
        ++i;
        Value v = Value::MakeArray();
        SkipWs();
        if (i < s.size() && s[i] == ']') { ++i; return v; }
        for (;;) {
            v.push(ParseValue(depth + 1));
            SkipWs();
            if (i >= s.size()) Fail("unterminated array");
            if (s[i] == ',') { ++i; continue; }
            if (s[i] == ']') { ++i; break; }
            Fail("expected ',' or ']'");
        }
        return v;
    }

    Value ParseObject(int depth) {
        ++i;
        Value v = Value::MakeObject();
        SkipWs();
        if (i < s.size() && s[i] == '}') { ++i; return v; }
        for (;;) {
            SkipWs();
            if (i >= s.size() || s[i] != '"') Fail("expected key");
            std::string key = ParseString();
            SkipWs();
            if (i >= s.size() || s[i] != ':') Fail("expected ':'");
            ++i;
            v.set(std::move(key), ParseValue(depth + 1));
            SkipWs();
            if (i >= s.size()) Fail("unterminated object");
            if (s[i] == ',') { ++i; continue; }
            if (s[i] == '}') { ++i; break; }
            Fail("expected ',' or '}'");
        }
        return v;
    }
};

void DumpString(std::string& out, const std::string& s) {
    out += '"';
    for (unsigned char c : s) {
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (c < 0x20) {
                char buf[8];
                std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                out += buf;
            } else {
                out += static_cast<char>(c);
            }
        }
    }
    out += '"';
}

void NewLine(std::string& out, int indent, int level) {
    if (indent < 0) return;
    out += '\n';
    out.append(static_cast<size_t>(indent) * static_cast<size_t>(level), ' ');
}

}  // namespace

Value Value::MakeArray() {
    Value v;
    v.type_ = Type::Array;
    return v;
}

Value Value::MakeObject() {
    Value v;
    v.type_ = Type::Object;
    return v;
}

bool Value::asBool(bool def) const { return type_ == Type::Bool ? bool_ : def; }
double Value::asNumber(double def) const { return type_ == Type::Number ? num_ : def; }
int64_t Value::asInt(int64_t def) const {
    return type_ == Type::Number ? static_cast<int64_t>(std::llround(num_)) : def;
}
const std::string& Value::asString() const { return type_ == Type::String ? str_ : kEmptyString; }
const Value::ArrayT& Value::items() const { return type_ == Type::Array ? arr_ : kEmptyArray; }
const Value::ObjectT& Value::members() const { return type_ == Type::Object ? obj_ : kEmptyObject; }

const Value* Value::find(std::string_view key) const {
    if (type_ != Type::Object) return nullptr;
    for (const auto& kv : obj_)
        if (kv.first == key) return &kv.second;
    return nullptr;
}

const Value& Value::operator[](std::string_view key) const {
    const Value* v = find(key);
    return v ? *v : kNull;
}

Value& Value::set(std::string key, Value v) {
    if (type_ == Type::Null) type_ = Type::Object;
    for (auto& kv : obj_) {
        if (kv.first == key) {
            kv.second = std::move(v);
            return kv.second;
        }
    }
    obj_.emplace_back(std::move(key), std::move(v));
    return obj_.back().second;
}

Value& Value::push(Value v) {
    if (type_ == Type::Null) type_ = Type::Array;
    arr_.push_back(std::move(v));
    return arr_.back();
}

std::string Value::dump(int indent) const {
    std::string out;
    dumpTo(out, indent, 0);
    return out;
}

void Value::dumpTo(std::string& out, int indent, int level) const {
    switch (type_) {
    case Type::Null: out += "null"; break;
    case Type::Bool: out += bool_ ? "true" : "false"; break;
    case Type::Number: {
        if (!std::isfinite(num_)) { out += "null"; break; }
        char buf[40];
        if (std::fabs(num_) < 1e15 && num_ == std::floor(num_))
            std::snprintf(buf, sizeof(buf), "%lld", static_cast<long long>(num_));
        else
            std::snprintf(buf, sizeof(buf), "%.17g", num_);
        out += buf;
        break;
    }
    case Type::String: DumpString(out, str_); break;
    case Type::Array:
        out += '[';
        for (size_t k = 0; k < arr_.size(); ++k) {
            if (k) out += ',';
            NewLine(out, indent, level + 1);
            arr_[k].dumpTo(out, indent, level + 1);
        }
        if (!arr_.empty()) NewLine(out, indent, level);
        out += ']';
        break;
    case Type::Object:
        out += '{';
        for (size_t k = 0; k < obj_.size(); ++k) {
            if (k) out += ',';
            NewLine(out, indent, level + 1);
            DumpString(out, obj_[k].first);
            out += indent >= 0 ? ": " : ":";
            obj_[k].second.dumpTo(out, indent, level + 1);
        }
        if (!obj_.empty()) NewLine(out, indent, level);
        out += '}';
        break;
    }
}

Value Value::parse(std::string_view text) {
    Parser p{text};
    if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF &&
        static_cast<unsigned char>(text[1]) == 0xBB && static_cast<unsigned char>(text[2]) == 0xBF)
        p.i = 3;
    Value v = p.ParseValue(0);
    p.SkipWs();
    if (p.i != text.size()) p.Fail("trailing characters");
    return v;
}

}  // namespace ddc::json
