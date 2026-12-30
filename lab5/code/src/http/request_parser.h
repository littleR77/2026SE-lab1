// Copyright 2026 R
// 逐步解析一个 HTTP/1.x 请求：数据分几次到达都可以，收到多少解析多少。
#ifndef HTTP_REQUEST_PARSER_H_
#define HTTP_REQUEST_PARSER_H_

#include <cstddef>
#include <string>

#include "http/message.h"

namespace ticketing {
namespace http {

class RequestParser {
 public:
  // 请求行、全部请求头和正文的长度上限（字节）。
  static constexpr size_t kMaxRequestLine = 8 * 1024;
  static constexpr size_t kMaxHeaders = 16 * 1024;
  static constexpr size_t kMaxBody = 256 * 1024;

  enum class State {
    kReading,  // 还需要更多数据
    kDone,     // request() 已经完整
    kError,    // 报文有误，应按 error_status() 回复
  };

  // 追加收到的数据并继续解析，返回当前状态。
  State Feed(const std::string& data);

  const Request& request() const { return request_; }
  int error_status() const { return error_status_; }

  // 客户端发送 "Expect: 100-continue" 并在等待许可时返回 true，只返回一次。
  bool TakeContinue();

 private:
  enum class Stage {
    kRequestLine,
    kHeaders,
    kBody,       // 按 Content-Length 读取
    kChunkSize,  // 以下四步按分块传输读取
    kChunkData,
    kChunkEnd,
    kTrailers,
    kDone,
    kError,
  };

  // 前进一步。数据不够或已经结束时返回 false。
  bool Step();
  bool Fail(int status);
  // 取出一行，不含换行。数据不够时返回 false；
  // 这一行超过 limit 字节时记为错误 status。
  bool TakeLine(size_t limit, int status, std::string* line);
  bool ParseRequestLine(const std::string& line);
  bool ParseHeader(const std::string& line);
  // 请求头结束：判断有没有正文、怎么读。
  bool StartBody();
  bool ParseChunkSize(const std::string& line);

  Stage stage_ = Stage::kRequestLine;
  Request request_;
  int error_status_ = 0;
  bool wants_continue_ = false;
  std::string buffer_;        // 收到但还没有解析的数据，从 pos_ 开始
  size_t pos_ = 0;
  size_t headers_size_ = 0;   // 已经读取的请求头总长度
  size_t body_left_ = 0;      // 正文或当前分块还差多少字节
};

}  // namespace http
}  // namespace ticketing

#endif  // HTTP_REQUEST_PARSER_H_
