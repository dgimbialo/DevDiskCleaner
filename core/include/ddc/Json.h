// Minimal JSON value, parser and writer (UTF-8). No third-party code.
#pragma once

#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ddc::json {

class ParseError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

class Value {
public:
    enum class Type { Null, Bool, Number, String, Array, Object };
    using ArrayT = std::vector<Value>;
    using ObjectT = std::vector<std::pair<std::string, Value>>;

    Value() = default;
    Value(std::nullptr_t) {}
    Value(bool b) : type_(Type::Bool), bool_(b) {}
    Value(int v) : type_(Type::Number), num_(static_cast<double>(v)) {}
    Value(int64_t v) : type_(Type::Number), num_(static_cast<double>(v)) {}
    Value(uint64_t v) : type_(Type::Number), num_(static_cast<double>(v)) {}
    Value(double v) : type_(Type::Number), num_(v) {}
    Value(const char* s) : type_(Type::String), str_(s ? s : "") {}
    Value(std::string s) : type_(Type::String), str_(std::move(s)) {}
    Value(std::string_view s) : type_(Type::String), str_(s) {}

    static Value MakeArray();
    static Value MakeObject();

    Type type() const { return type_; }
    bool isNull() const { return type_ == Type::Null; }
    bool isString() const { return type_ == Type::String; }
    bool isArray() const { return type_ == Type::Array; }
    bool isObject() const { return type_ == Type::Object; }

    bool asBool(bool def = false) const;
    double asNumber(double def = 0) const;
    int64_t asInt(int64_t def = 0) const;
    const std::string& asString() const;     // empty when not a string
    const ArrayT& items() const;             // empty when not an array
    const ObjectT& members() const;          // empty when not an object

    const Value* find(std::string_view key) const;
    const Value& operator[](std::string_view key) const;  // null value when missing

    Value& set(std::string key, Value v);  // turns null into an object
    Value& push(Value v);                  // turns null into an array

    std::string dump(int indent = -1) const;
    static Value parse(std::string_view text);  // throws ParseError

private:
    void dumpTo(std::string& out, int indent, int level) const;

    Type type_ = Type::Null;
    bool bool_ = false;
    double num_ = 0;
    std::string str_;
    ArrayT arr_;
    ObjectT obj_;
};

}  // namespace ddc::json
