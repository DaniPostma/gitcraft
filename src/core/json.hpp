#pragma once

#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace gitcraft::json {

struct JsonValue;
using JsonArray = std::vector<JsonValue>;
using JsonObject = std::map<std::string, JsonValue>;

struct JsonValue {
  using Variant = std::variant<std::nullptr_t, bool, int64_t, double, std::string, JsonArray, JsonObject>;
  Variant data{nullptr};

  JsonValue() = default;
  JsonValue(std::nullptr_t) : data(nullptr) {}
  JsonValue(bool b) : data(b) {}
  JsonValue(int i) : data(static_cast<int64_t>(i)) {}
  JsonValue(int64_t i) : data(i) {}
  JsonValue(double d) : data(d) {}
  JsonValue(const char* s) : data(std::string(s ? s : "")) {}
  JsonValue(std::string s) : data(std::move(s)) {}
  JsonValue(JsonArray a) : data(std::move(a)) {}
  JsonValue(JsonObject o) : data(std::move(o)) {}

  bool is_null() const { return std::holds_alternative<std::nullptr_t>(data); }
  bool is_bool() const { return std::holds_alternative<bool>(data); }
  bool is_int() const { return std::holds_alternative<int64_t>(data); }
  bool is_double() const { return std::holds_alternative<double>(data); }
  bool is_number() const { return is_int() || is_double(); }
  bool is_string() const { return std::holds_alternative<std::string>(data); }
  bool is_array() const { return std::holds_alternative<JsonArray>(data); }
  bool is_object() const { return std::holds_alternative<JsonObject>(data); }

  bool as_bool(bool def = false) const {
    return is_bool() ? std::get<bool>(data) : def;
  }
  int64_t as_int(int64_t def = 0) const {
    if (is_int()) return std::get<int64_t>(data);
    if (is_double()) return static_cast<int64_t>(std::get<double>(data));
    return def;
  }
  double as_double(double def = 0.0) const {
    if (is_double()) return std::get<double>(data);
    if (is_int()) return static_cast<double>(std::get<int64_t>(data));
    return def;
  }
  const std::string& as_string() const {
    static const std::string empty;
    return is_string() ? std::get<std::string>(data) : empty;
  }
  std::string as_string_or(std::string def) const {
    return is_string() ? std::get<std::string>(data) : std::move(def);
  }
  const JsonArray& as_array() const {
    static const JsonArray empty;
    return is_array() ? std::get<JsonArray>(data) : empty;
  }
  const JsonObject& as_object() const {
    static const JsonObject empty;
    return is_object() ? std::get<JsonObject>(data) : empty;
  }

  const JsonValue* get(std::string_view key) const {
    if (!is_object()) return nullptr;
    const auto& obj = std::get<JsonObject>(data);
    auto it = obj.find(std::string(key));
    return it != obj.end() ? &it->second : nullptr;
  }

  std::string get_string(std::string_view key, std::string def = "") const {
    const auto* v = get(key);
    return (v && v->is_string()) ? v->as_string() : std::move(def);
  }

  int64_t get_int(std::string_view key, int64_t def = 0) const {
    const auto* v = get(key);
    return (v && v->is_number()) ? v->as_int(def) : def;
  }

  bool get_bool(std::string_view key, bool def = false) const {
    const auto* v = get(key);
    return (v && v->is_bool()) ? v->as_bool(def) : def;
  }
};

inline void escape_string(std::string_view s, std::string& out) {
  out.push_back('"');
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
          std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(c));
          out += buf;
        } else {
          out.push_back(static_cast<char>(c));
        }
        break;
    }
  }
  out.push_back('"');
}

inline void dump_impl(const JsonValue& v, std::string& out, bool pretty, int indent) {
  if (v.is_null()) {
    out += "null";
  } else if (v.is_bool()) {
    out += v.as_bool() ? "true" : "false";
  } else if (v.is_int()) {
    out += std::to_string(v.as_int());
  } else if (v.is_double()) {
    double d = v.as_double();
    if (!std::isfinite(d)) {
      out += "null";
    } else {
      std::ostringstream oss;
      oss << d;
      out += oss.str();
    }
  } else if (v.is_string()) {
    escape_string(v.as_string(), out);
  } else if (v.is_array()) {
    const auto& arr = v.as_array();
    if (arr.empty()) {
      out += "[]";
      return;
    }
    out.push_back('[');
    for (size_t i = 0; i < arr.size(); ++i) {
      if (i > 0) out.push_back(',');
      if (pretty) {
        out.push_back('\n');
        out.append(static_cast<size_t>((indent + 1) * 2), ' ');
      }
      dump_impl(arr[i], out, pretty, indent + 1);
    }
    if (pretty) {
      out.push_back('\n');
      out.append(static_cast<size_t>(indent * 2), ' ');
    }
    out.push_back(']');
  } else if (v.is_object()) {
    const auto& obj = v.as_object();
    if (obj.empty()) {
      out += "{}";
      return;
    }
    out.push_back('{');
    bool first = true;
    for (const auto& [k, val] : obj) {
      if (!first) out.push_back(',');
      first = false;
      if (pretty) {
        out.push_back('\n');
        out.append(static_cast<size_t>((indent + 1) * 2), ' ');
      }
      escape_string(k, out);
      out.push_back(':');
      if (pretty) out.push_back(' ');
      dump_impl(val, out, pretty, indent + 1);
    }
    if (pretty) {
      out.push_back('\n');
      out.append(static_cast<size_t>(indent * 2), ' ');
    }
    out.push_back('}');
  }
}

inline std::string dump(const JsonValue& v, bool pretty = false) {
  std::string out;
  out.reserve(128);
  dump_impl(v, out, pretty, 0);
  return out;
}

class Parser {
 public:
  explicit Parser(std::string_view input) : input_(input) {}

  std::optional<JsonValue> parse() {
    skip_ws();
    auto val = parse_value();
    if (!val) return std::nullopt;
    skip_ws();
    if (pos_ != input_.size()) return std::nullopt;
    return val;
  }

 private:
  std::string_view input_;
  size_t pos_ = 0;

  void skip_ws() {
    while (pos_ < input_.size()) {
      char c = input_[pos_];
      if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
        ++pos_;
      } else {
        break;
      }
    }
  }

  bool consume(char expected) {
    if (pos_ < input_.size() && input_[pos_] == expected) {
      ++pos_;
      return true;
    }
    return false;
  }

  std::optional<JsonValue> parse_value() {
    skip_ws();
    if (pos_ >= input_.size()) return std::nullopt;
    char c = input_[pos_];
    if (c == '"') {
      auto s = parse_string();
      if (!s) return std::nullopt;
      return JsonValue(std::move(*s));
    }
    if (c == '{') return parse_object();
    if (c == '[') return parse_array();
    if (c == 't') {
      if (input_.substr(pos_, 4) == "true") {
        pos_ += 4;
        return JsonValue(true);
      }
      return std::nullopt;
    }
    if (c == 'f') {
      if (input_.substr(pos_, 5) == "false") {
        pos_ += 5;
        return JsonValue(false);
      }
      return std::nullopt;
    }
    if (c == 'n') {
      if (input_.substr(pos_, 4) == "null") {
        pos_ += 4;
        return JsonValue(nullptr);
      }
      return std::nullopt;
    }
    if (c == '-' || std::isdigit(static_cast<unsigned char>(c))) {
      return parse_number();
    }
    return std::nullopt;
  }

  static void append_utf8(uint32_t cp, std::string& out) {
    if (cp <= 0x7F) {
      out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FF) {
      out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
      out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0xFFFF) {
      out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
      out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
      out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0x10FFFF) {
      out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
      out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
      out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
      out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
  }

  std::optional<uint32_t> parse_hex4() {
    if (pos_ + 4 > input_.size()) return std::nullopt;
    uint32_t val = 0;
    for (int i = 0; i < 4; ++i) {
      char c = input_[pos_++];
      val <<= 4;
      if (c >= '0' && c <= '9') val |= static_cast<uint32_t>(c - '0');
      else if (c >= 'a' && c <= 'f') val |= static_cast<uint32_t>(c - 'a' + 10);
      else if (c >= 'A' && c <= 'F') val |= static_cast<uint32_t>(c - 'A' + 10);
      else return std::nullopt;
    }
    return val;
  }

  std::optional<std::string> parse_string() {
    if (!consume('"')) return std::nullopt;
    std::string out;
    while (pos_ < input_.size()) {
      char c = input_[pos_++];
      if (c == '"') return out;
      if (static_cast<unsigned char>(c) < 0x20) return std::nullopt;
      if (c == '\\') {
        if (pos_ >= input_.size()) return std::nullopt;
        char esc = input_[pos_++];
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
            auto cp = parse_hex4();
            if (!cp) return std::nullopt;
            if (*cp >= 0xD800 && *cp <= 0xDBFF) {
              if (pos_ + 2 <= input_.size() && input_[pos_] == '\\' && input_[pos_ + 1] == 'u') {
                pos_ += 2;
                auto low = parse_hex4();
                if (!low || *low < 0xDC00 || *low > 0xDFFF) return std::nullopt;
                uint32_t full = 0x10000 + (((*cp - 0xD800) << 10) | (*low - 0xDC00));
                append_utf8(full, out);
              } else {
                return std::nullopt;
              }
            } else {
              append_utf8(*cp, out);
            }
            break;
          }
          default: return std::nullopt;
        }
      } else {
        out.push_back(c);
      }
    }
    return std::nullopt;
  }

  std::optional<JsonValue> parse_number() {
    size_t start = pos_;
    if (input_[pos_] == '-') ++pos_;
    if (pos_ >= input_.size() || !std::isdigit(static_cast<unsigned char>(input_[pos_]))) {
      return std::nullopt;
    }
    if (input_[pos_] == '0') {
      ++pos_;
    } else {
      while (pos_ < input_.size() && std::isdigit(static_cast<unsigned char>(input_[pos_]))) {
        ++pos_;
      }
    }
    bool is_float = false;
    if (pos_ < input_.size() && input_[pos_] == '.') {
      is_float = true;
      ++pos_;
      if (pos_ >= input_.size() || !std::isdigit(static_cast<unsigned char>(input_[pos_]))) {
        return std::nullopt;
      }
      while (pos_ < input_.size() && std::isdigit(static_cast<unsigned char>(input_[pos_]))) {
        ++pos_;
      }
    }
    if (pos_ < input_.size() && (input_[pos_] == 'e' || input_[pos_] == 'E')) {
      is_float = true;
      ++pos_;
      if (pos_ < input_.size() && (input_[pos_] == '+' || input_[pos_] == '-')) ++pos_;
      if (pos_ >= input_.size() || !std::isdigit(static_cast<unsigned char>(input_[pos_]))) {
        return std::nullopt;
      }
      while (pos_ < input_.size() && std::isdigit(static_cast<unsigned char>(input_[pos_]))) {
        ++pos_;
      }
    }
    std::string num_str(input_.substr(start, pos_ - start));
    if (is_float) {
      char* end = nullptr;
      double d = std::strtod(num_str.c_str(), &end);
      if (end != num_str.c_str() + num_str.size()) return std::nullopt;
      return JsonValue(d);
    } else {
      char* end = nullptr;
      long long i = std::strtoll(num_str.c_str(), &end, 10);
      if (end != num_str.c_str() + num_str.size()) {
        double d = std::strtod(num_str.c_str(), &end);
        if (end != num_str.c_str() + num_str.size()) return std::nullopt;
        return JsonValue(d);
      }
      return JsonValue(static_cast<int64_t>(i));
    }
  }

  std::optional<JsonValue> parse_array() {
    if (!consume('[')) return std::nullopt;
    JsonArray arr;
    skip_ws();
    if (consume(']')) return JsonValue(std::move(arr));
    while (true) {
      auto val = parse_value();
      if (!val) return std::nullopt;
      arr.push_back(std::move(*val));
      skip_ws();
      if (consume(']')) return JsonValue(std::move(arr));
      if (!consume(',')) return std::nullopt;
    }
  }

  std::optional<JsonValue> parse_object() {
    if (!consume('{')) return std::nullopt;
    JsonObject obj;
    skip_ws();
    if (consume('}')) return JsonValue(std::move(obj));
    while (true) {
      skip_ws();
      auto key = parse_string();
      if (!key) return std::nullopt;
      skip_ws();
      if (!consume(':')) return std::nullopt;
      auto val = parse_value();
      if (!val) return std::nullopt;
      obj[std::move(*key)] = std::move(*val);
      skip_ws();
      if (consume('}')) return JsonValue(std::move(obj));
      if (!consume(',')) return std::nullopt;
    }
  }
};

inline std::optional<JsonValue> parse(std::string_view input) {
  return Parser(input).parse();
}

}  // namespace gitcraft::json
