// Copyright 2026 R
#include "http/message.h"

#include <ctime>
#include <string>

#include "common/text_util.h"

namespace ticketing {
namespace http {
namespace {

const char* ReasonPhrase(int status) {
  switch (status) {
    case 200: return "OK";
    case 201: return "Created";
    case 204: return "No Content";
    case 400: return "Bad Request";
    case 401: return "Unauthorized";
    case 403: return "Forbidden";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 409: return "Conflict";
    case 413: return "Content Too Large";
    case 414: return "URI Too Long";
    case 415: return "Unsupported Media Type";
    case 422: return "Unprocessable Content";
    case 431: return "Request Header Fields Too Large";
    case 501: return "Not Implemented";
    case 503: return "Service Unavailable";
    case 505: return "HTTP Version Not Supported";
    default: return "Error";
  }
}

// 当前时间，格式如 "Tue, 08 Dec 2026 12:02:08 GMT"。
// 星期和月份不用 strftime 的 %a、%b，因为它们会随系统语言变化。
std::string HttpDate() {
  static const char* const kDays[] = {"Sun", "Mon", "Tue", "Wed",
                                      "Thu", "Fri", "Sat"};
  static const char* const kMonths[] = {"Jan", "Feb", "Mar", "Apr",
                                        "May", "Jun", "Jul", "Aug",
                                        "Sep", "Oct", "Nov", "Dec"};
  const std::time_t now = std::time(nullptr);
  std::tm utc = {};
#ifdef _WIN32
  gmtime_s(&utc, &now);
#else
  gmtime_r(&now, &utc);
#endif
  char rest[32] = "";
  std::strftime(rest, sizeof(rest), " %Y %H:%M:%S GMT", &utc);
  const std::string day = (utc.tm_mday < 10 ? "0" : "") +
                          std::to_string(utc.tm_mday);
  return std::string(kDays[utc.tm_wday]) + ", " + day + " " +
         kMonths[utc.tm_mon] + rest;
}

}  // namespace

bool Request::Header(const std::string& name, std::string* value) const {
  int count = 0;
  for (const auto& header : headers) {
    if (header.first != name) continue;
    *value = header.second;
    ++count;
  }
  return count == 1;
}

std::string Response::Serialize(bool include_body) const {
  std::string out =
      "HTTP/1.1 " + std::to_string(status) + " " + ReasonPhrase(status) +
      "\r\nDate: " + HttpDate() +
      // 响应里有登录令牌和账号资料，不允许缓存。
      "\r\nCache-Control: no-store" +
      // 每个连接只处理一个请求，客户端不必等待也不会复用连接。
      "\r\nConnection: close";
  for (const auto& header : headers) {
    out += "\r\n" + header.first + ": " + header.second;
  }
  // 204 没有正文，也不能带 Content-Length。
  if (status != 204) {
    if (!body.empty()) out += "\r\nContent-Type: application/json";
    out += "\r\nContent-Length: " + std::to_string(body.size());
  }
  out += "\r\n\r\n";
  if (include_body && status != 204) out += body;
  return out;
}

bool PercentDecode(const std::string& text, bool form, std::string* out) {
  out->clear();
  for (size_t i = 0; i < text.size(); ++i) {
    if (text[i] == '+' && form) {
      out->push_back(' ');
    } else if (text[i] != '%') {
      out->push_back(text[i]);
    } else {
      if (i + 2 >= text.size()) return false;
      const int high = HexValue(text[i + 1]);
      const int low = HexValue(text[i + 2]);
      if (high < 0 || low < 0) return false;
      out->push_back(static_cast<char>(high * 16 + low));
      i += 2;
    }
  }
  return true;
}

bool ParseQuery(const std::string& query, Fields* out) {
  out->clear();
  size_t start = 0;
  while (start < query.size()) {
    size_t end = query.find('&', start);
    if (end == std::string::npos) end = query.size();
    const std::string item = query.substr(start, end - start);
    start = end + 1;
    if (item.empty()) continue;
    const size_t equal = item.find('=');
    std::string name, value;
    if (!PercentDecode(item.substr(0, equal), true, &name)) return false;
    if (equal != std::string::npos &&
        !PercentDecode(item.substr(equal + 1), true, &value)) {
      return false;
    }
    out->emplace_back(name, value);
  }
  return true;
}

}  // namespace http
}  // namespace ticketing
