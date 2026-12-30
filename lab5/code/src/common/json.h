// Copyright 2026 R
// 接口用到的 JSON 读写。
//
// 公共接口的请求正文都是只含标量的单层对象，所以读取时只保存最外层的成员，
// 嵌套的数组和对象只检查语法。检查过程不用递归，嵌套再深也不会耗尽栈空间。
#ifndef COMMON_JSON_H_
#define COMMON_JSON_H_

#include <cstdint>
#include <string>
#include <vector>

namespace ticketing {

enum class JsonType { kNull, kBool, kNumber, kString, kArray, kObject };

// 最外层对象的一个成员。
struct JsonMember {
  std::string name;
  JsonType type = JsonType::kNull;
  std::string text;  // 字符串的内容或数字的原文，其他类型为空
};

enum class JsonResult {
  kOk,
  kMalformed,  // 不是 UTF-8 编码的合法 JSON，或对象中有重复字段
  kNotObject,  // 是合法 JSON，但最外层不是对象
};

// 解析一个 JSON 对象。只有返回 kOk 时 *members 才有意义。
JsonResult ParseJsonObject(const std::string& text,
                           std::vector<JsonMember>* members);

// 按精确的十进制值把数字原文转换为整数：990、990.0 和 9.9e2 都是 990。
// 有小数部分，或不在 [min, max] 内时返回 false。
bool JsonNumberToInt(const std::string& number, int64_t min, int64_t max,
                     int64_t* out);

// 把文本转义并加上双引号。
std::string JsonQuote(const std::string& text);

}  // namespace ticketing

#endif  // COMMON_JSON_H_
