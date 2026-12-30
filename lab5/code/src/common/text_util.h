// Copyright 2026 R
// 文本工具：UTF-8、十六进制和大小写。
#ifndef COMMON_TEXT_UTIL_H_
#define COMMON_TEXT_UTIL_H_

#include <cstdint>
#include <string>

namespace ticketing {

// 文本包含多少个 Unicode 标量（一个汉字或表情算一个）。
// 不是合法的 UTF-8 时返回 -1，包括过长编码和代理码点。
int CountScalars(const std::string& text);

// 把一个码点编码为 UTF-8，追加到 out 末尾。
void AppendUtf8(uint32_t code_point, std::string* out);

// 十六进制数字的值；不是十六进制数字时返回 -1。
int HexValue(char c);

// 把英文字母转为小写，其他字符不变，与系统语言无关。
std::string ToLower(std::string text);

}  // namespace ticketing

#endif  // COMMON_TEXT_UTIL_H_
