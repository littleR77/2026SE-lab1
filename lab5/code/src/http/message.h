// Copyright 2026 R
// HTTP 请求和响应。
#ifndef HTTP_MESSAGE_H_
#define HTTP_MESSAGE_H_

#include <string>
#include <utility>
#include <vector>

namespace ticketing {
namespace http {

using Fields = std::vector<std::pair<std::string, std::string>>;

struct Request {
  std::string method;
  std::string path;   // 未解码，不含查询串
  std::string query;  // 未解码，不含问号
  Fields headers;     // 名称已转为小写，取值已去掉两端空白
  std::string body;
  bool body_too_large = false;  // 正文超过上限，没有读取

  // 取出一个请求头。没有出现或重复出现时返回 false。
  bool Header(const std::string& name, std::string* value) const;
};

struct Response {
  int status = 200;
  std::string body;  // JSON；为空表示没有正文
  Fields headers;    // 除通用响应头以外的响应头

  // 转成可以直接发送的报文。HEAD 请求不发送正文，但响应头与 GET 相同。
  std::string Serialize(bool include_body) const;
};

// 把 %XX 还原成字节，form 为 true 时加号表示空格。编码有误时返回 false。
bool PercentDecode(const std::string& text, bool form, std::string* out);

// 拆分查询串，例如 "id=I7&x=1"。编码有误时返回 false。
bool ParseQuery(const std::string& query, Fields* out);

}  // namespace http
}  // namespace ticketing

#endif  // HTTP_MESSAGE_H_
