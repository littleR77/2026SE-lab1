// Copyright 2026 R
#include "common/json.h"

#include <algorithm>
#include <cstdio>
#include <memory>
#include <string>
#include <unordered_set>
#include <vector>

#include "common/text_util.h"

namespace ticketing {
namespace {

bool IsDigit(char c) { return c >= '0' && c <= '9'; }

// 逐个字符检查 JSON。用 levels_ 记录还没有结束的数组和对象，代替递归。
class Parser {
 public:
  Parser(const std::string& text, std::vector<JsonMember>* members)
      : text_(text), members_(members) {}

  JsonResult Run() {
    if (CountScalars(text_) < 0) return JsonResult::kMalformed;
    bool top_is_object = false;
    bool first = true;
    // 每一轮读一个值，再处理它后面的逗号和右括号。
    while (true) {
      SkipSpace();
      JsonMember value;
      value.name = name_;
      bool opened = false;  // 是否进入了一个非空的数组或对象
      if (Peek() == '{' || Peek() == '[') {
        const bool object = Peek() == '{';
        value.type = object ? JsonType::kObject : JsonType::kArray;
        if (first) top_is_object = object;
        if (InTopObject()) members_->push_back(value);
        if (!Open(object, &opened)) return JsonResult::kMalformed;
      } else {
        if (!ReadScalar(&value)) return JsonResult::kMalformed;
        if (InTopObject()) members_->push_back(value);
      }
      first = false;
      if (opened) continue;
      bool finished = false;
      if (!AfterValue(&finished)) return JsonResult::kMalformed;
      if (finished) break;
    }
    return top_is_object ? JsonResult::kOk : JsonResult::kNotObject;
  }

 private:
  // 对象中已经出现过的字段名，用来发现重复。
  using Names = std::unordered_set<std::string>;

  // 当前字符；到结尾时返回 '\0'（JSON 的语法字符里没有它）。
  char Peek() const { return pos_ < text_.size() ? text_[pos_] : '\0'; }
  bool InTopObject() const {
    return levels_.size() == 1 && levels_.back() != nullptr;
  }

  void SkipSpace() {
    while (Peek() == ' ' || Peek() == '\t' || Peek() == '\n' ||
           Peek() == '\r') {
      ++pos_;
    }
  }

  // 读左括号。空的数组和对象当场结束；否则 *opened 为 true，接着读第一个值。
  bool Open(bool object, bool* opened) {
    ++pos_;
    SkipSpace();
    if (Peek() == (object ? '}' : ']')) {
      ++pos_;
      return true;
    }
    levels_.push_back(object ? std::make_unique<Names>() : nullptr);
    *opened = true;
    return !object || ReadName();
  }

  // 一个值结束以后：遇到逗号就准备读下一个值；遇到右括号就退回上一层；
  // 最外层的值结束时 *finished 为 true，此时后面不能再有内容。
  bool AfterValue(bool* finished) {
    while (true) {
      SkipSpace();
      if (levels_.empty()) {
        *finished = true;
        return pos_ == text_.size();
      }
      const bool object = levels_.back() != nullptr;
      const char c = Peek();
      if (c == ',') {
        ++pos_;
        if (!object) return true;
        SkipSpace();
        return ReadName();
      }
      if (c != (object ? '}' : ']')) return false;
      ++pos_;
      levels_.pop_back();
    }
  }

  // 读字段名和后面的冒号。
  bool ReadName() {
    if (!ReadString(&name_)) return false;
    if (!levels_.back()->insert(name_).second) return false;  // 重复字段
    SkipSpace();
    if (Peek() != ':') return false;
    ++pos_;
    return true;
  }

  bool ReadScalar(JsonMember* value) {
    const char c = Peek();
    if (c == '"') {
      value->type = JsonType::kString;
      return ReadString(&value->text);
    }
    if (c == '-' || IsDigit(c)) {
      value->type = JsonType::kNumber;
      return ReadNumber(&value->text);
    }
    if (ReadWord("true") || ReadWord("false")) {
      value->type = JsonType::kBool;
      return true;
    }
    value->type = JsonType::kNull;
    return ReadWord("null");
  }

  bool ReadWord(const std::string& word) {
    if (text_.compare(pos_, word.size(), word) != 0) return false;
    pos_ += word.size();
    return true;
  }

  // 至少一位数字。
  bool ReadDigits() {
    if (!IsDigit(Peek())) return false;
    while (IsDigit(Peek())) ++pos_;
    return true;
  }

  bool ReadNumber(std::string* out) {
    const size_t start = pos_;
    if (Peek() == '-') ++pos_;
    if (Peek() == '0') {
      ++pos_;  // 0 后面不能再跟数字，例如 012
    } else if (!ReadDigits()) {
      return false;
    }
    if (Peek() == '.') {
      ++pos_;
      if (!ReadDigits()) return false;
    }
    if (Peek() == 'e' || Peek() == 'E') {
      ++pos_;
      if (Peek() == '+' || Peek() == '-') ++pos_;
      if (!ReadDigits()) return false;
    }
    *out = text_.substr(start, pos_ - start);
    return true;
  }

  bool ReadString(std::string* out) {
    out->clear();
    if (Peek() != '"') return false;
    ++pos_;
    while (pos_ < text_.size()) {
      const char c = text_[pos_++];
      if (c == '"') return true;
      if (static_cast<unsigned char>(c) < 0x20) return false;
      if (c != '\\') {
        out->push_back(c);
      } else if (!ReadEscape(out)) {
        return false;
      }
    }
    return false;
  }

  bool ReadEscape(std::string* out) {
    const char c = Peek();
    ++pos_;
    switch (c) {
      case '"':
      case '\\':
      case '/': out->push_back(c); return true;
      case 'b': out->push_back('\b'); return true;
      case 'f': out->push_back('\f'); return true;
      case 'n': out->push_back('\n'); return true;
      case 'r': out->push_back('\r'); return true;
      case 't': out->push_back('\t'); return true;
      case 'u': break;
      default: return false;
    }
    uint32_t code = 0;
    if (!ReadHex4(&code)) return false;
    // 高位代理后面紧跟低位代理时，合成一个码点。
    if (code >= 0xD800 && code <= 0xDBFF && Peek() == '\\' &&
        pos_ + 1 < text_.size() && text_[pos_ + 1] == 'u') {
      const size_t saved = pos_;
      pos_ += 2;
      uint32_t low = 0;
      if (!ReadHex4(&low)) return false;
      if (low >= 0xDC00 && low <= 0xDFFF) {
        code = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
      } else {
        pos_ = saved;
      }
    }
    // 单独的代理在语法上合法，但不是有效字符。照样编码后保留下来，
    // 之后按 Unicode 标量检查取值时会被 CountScalars 判为不合规。
    AppendUtf8(code, out);
    return true;
  }

  bool ReadHex4(uint32_t* out) {
    *out = 0;
    for (int i = 0; i < 4; ++i) {
      const int value = HexValue(Peek());
      if (value < 0) return false;
      *out = *out * 16 + static_cast<uint32_t>(value);
      ++pos_;
    }
    return true;
  }

  const std::string& text_;
  std::vector<JsonMember>* members_;
  size_t pos_ = 0;
  // 还没有结束的各层：对象保存字段名，数组为空指针。
  std::vector<std::unique_ptr<Names>> levels_;
  std::string name_;  // 正在读取的值的字段名
};

}  // namespace

JsonResult ParseJsonObject(const std::string& text,
                           std::vector<JsonMember>* members) {
  members->clear();
  return Parser(text, members).Run();
}

bool JsonNumberToInt(const std::string& number, int64_t min, int64_t max,
                     int64_t* out) {
  // 写成“整数部分和小数部分连起来的数字串 × 10 的 exponent 次方”。
  const size_t e = std::min(number.find_first_of("eE"), number.size());
  std::string digits;
  int64_t exponent = 0;
  bool in_fraction = false;
  for (size_t i = 0; i < e; ++i) {
    if (number[i] == '.') in_fraction = true;
    if (!IsDigit(number[i])) continue;  // 负号和小数点
    digits += number[i];
    if (in_fraction) --exponent;
  }
  // 指数再大也没有意义，到上限就不再增加，避免溢出。
  constexpr int64_t kLimit = 1000000000000;
  int64_t power = 0;
  for (size_t i = e; i < number.size(); ++i) {
    if (!IsDigit(number[i])) continue;  // e 和指数的正负号
    power = std::min<int64_t>(power * 10 + (number[i] - '0'), kLimit);
  }
  exponent += number.find('-', e) == std::string::npos ? power : -power;

  // 去掉开头和末尾的零。全是零时，无论指数和符号，值都是 0。
  const size_t first = digits.find_first_not_of('0');
  int64_t value = 0;
  if (first != std::string::npos) {
    const size_t last = digits.find_last_not_of('0');
    exponent += static_cast<int64_t>(digits.size() - 1 - last);
    digits = digits.substr(first, last - first + 1);
    if (exponent < 0) return false;  // 有非零的小数部分
    if (static_cast<int64_t>(digits.size()) + exponent > 18) return false;
    for (const char c : digits) value = value * 10 + (c - '0');
    for (; exponent > 0; --exponent) value *= 10;
    if (number[0] == '-') value = -value;
  }
  if (value < min || value > max) return false;
  *out = value;
  return true;
}

std::string JsonQuote(const std::string& text) {
  std::string out = "\"";
  for (const char c : text) {
    const unsigned char byte = static_cast<unsigned char>(c);
    if (c == '"' || c == '\\') {
      out += '\\';
      out += c;
    } else if (byte < 0x20 || byte == 0x7F) {
      char buffer[8];
      snprintf(buffer, sizeof(buffer), "\\u%04x", static_cast<unsigned>(byte));
      out += buffer;
    } else {
      out += c;
    }
  }
  out += '"';
  return out;
}

}  // namespace ticketing
