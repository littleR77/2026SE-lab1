// Copyright 2026 R
#include "http/request_parser.h"

#include <algorithm>
#include <cstring>
#include <string>

#include "common/text_util.h"

namespace ticketing {
namespace http {
namespace {

// 请求方法和请求头名称允许使用的字符（RFC 9110 的 token）。
bool IsToken(const std::string& text) {
  if (text.empty()) return false;
  for (const char c : text) {
    const bool letter = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
    const bool digit = c >= '0' && c <= '9';
    const bool symbol = c != '\0' && std::strchr("!#$%&'*+-.^_`|~", c);
    if (!letter && !digit && !symbol) return false;
  }
  return true;
}

bool IsControl(char c) {
  const unsigned char byte = static_cast<unsigned char>(c);
  return byte < 0x20 || byte == 0x7F;
}

std::string TrimBlank(const std::string& text) {
  const size_t begin = text.find_first_not_of(" \t");
  if (begin == std::string::npos) return "";
  return text.substr(begin, text.find_last_not_of(" \t") - begin + 1);
}

}  // namespace

RequestParser::State RequestParser::Feed(const std::string& data) {
  buffer_ += data;
  while (Step()) {
  }
  buffer_.erase(0, pos_);
  pos_ = 0;
  if (stage_ == Stage::kDone) return State::kDone;
  return stage_ == Stage::kError ? State::kError : State::kReading;
}

bool RequestParser::TakeContinue() {
  const bool result = wants_continue_;
  wants_continue_ = false;
  return result;
}

bool RequestParser::Fail(int status) {
  stage_ = Stage::kError;
  error_status_ = status;
  return false;
}

bool RequestParser::TakeLine(size_t limit, int status, std::string* line) {
  const size_t end = buffer_.find('\n', pos_);
  const size_t length =
      (end == std::string::npos ? buffer_.size() : end) - pos_;
  if (length > limit) return Fail(status);
  if (end == std::string::npos) return false;
  line->assign(buffer_, pos_, length);
  if (!line->empty() && line->back() == '\r') line->pop_back();
  pos_ = end + 1;
  return true;
}

bool RequestParser::Step() {
  std::string line;
  switch (stage_) {
    case Stage::kRequestLine:
      if (!TakeLine(kMaxRequestLine, 414, &line)) return false;
      // 请求行之前允许有空行。
      return line.empty() || ParseRequestLine(line);
    case Stage::kHeaders:
    case Stage::kTrailers:
      if (!TakeLine(kMaxHeaders - headers_size_, 431, &line)) return false;
      headers_size_ += line.size();
      if (stage_ == Stage::kHeaders) {
        return line.empty() ? StartBody() : ParseHeader(line);
      }
      // 分块传输末尾的附加字段用不到，读完即可。
      if (line.empty()) stage_ = Stage::kDone;
      return true;
    case Stage::kBody:
    case Stage::kChunkData: {
      const size_t count = std::min(body_left_, buffer_.size() - pos_);
      request_.body.append(buffer_, pos_, count);
      pos_ += count;
      body_left_ -= count;
      if (body_left_ > 0) return false;
      stage_ = stage_ == Stage::kBody ? Stage::kDone : Stage::kChunkEnd;
      return true;
    }
    case Stage::kChunkSize:
      return TakeLine(kMaxRequestLine, 400, &line) && ParseChunkSize(line);
    case Stage::kChunkEnd:
      if (!TakeLine(kMaxRequestLine, 400, &line)) return false;
      if (!line.empty()) return Fail(400);
      stage_ = Stage::kChunkSize;
      return true;
    case Stage::kDone:
    case Stage::kError:
      return false;
  }
  return false;
}

bool RequestParser::ParseRequestLine(const std::string& line) {
  // 形如 "GET /v1/item?id=I7 HTTP/1.1"，正好两个空格。
  const size_t first = line.find(' ');
  const size_t second =
      first == std::string::npos ? first : line.find(' ', first + 1);
  if (second == std::string::npos) return Fail(400);
  request_.method = line.substr(0, first);
  std::string target = line.substr(first + 1, second - first - 1);
  const std::string version = line.substr(second + 1);
  if (!IsToken(request_.method) || target.empty() ||
      std::any_of(target.begin(), target.end(), IsControl)) {
    return Fail(400);
  }
  if (version != "HTTP/1.1" && version != "HTTP/1.0") {
    return Fail(version.compare(0, 5, "HTTP/") == 0 ? 505 : 400);
  }
  // 经过代理的请求可能带完整地址，去掉 "http://主机" 部分。
  if (target[0] != '/') {
    const size_t scheme = target.find("://");
    if (scheme != std::string::npos) {
      const size_t path = target.find_first_of("/?", scheme + 3);
      target = path == std::string::npos ? "/" : target.substr(path);
      if (target[0] == '?') target.insert(0, "/");
    }
  }
  const size_t question = target.find('?');
  request_.path = target.substr(0, question);
  if (question != std::string::npos) {
    request_.query = target.substr(question + 1);
  }
  stage_ = Stage::kHeaders;
  return true;
}

bool RequestParser::ParseHeader(const std::string& line) {
  // 名称和冒号之间不能有空格，也不接受已废弃的折行写法。
  const size_t colon = line.find(':');
  if (colon == std::string::npos) return Fail(400);
  const std::string name = line.substr(0, colon);
  const std::string value = TrimBlank(line.substr(colon + 1));
  if (!IsToken(name)) return Fail(400);
  for (const char c : value) {
    if (IsControl(c) && c != '\t') return Fail(400);
  }
  request_.headers.emplace_back(ToLower(name), value);
  return true;
}

bool RequestParser::StartBody() {
  std::string expect;
  std::string length;
  bool chunked = false;
  for (const auto& header : request_.headers) {
    if (header.first == "transfer-encoding") {
      if (chunked || ToLower(header.second) != "chunked") return Fail(501);
      chunked = true;
    } else if (header.first == "content-length") {
      // 重复出现时必须一致，否则无法确定正文到哪里结束。
      if (!length.empty() && length != header.second) return Fail(400);
      length = header.second;
      if (length.empty() ||
          length.find_first_not_of("0123456789") != std::string::npos) {
        return Fail(400);
      }
    } else if (header.first == "expect") {
      expect = ToLower(header.second);
    }
  }
  if (chunked && !length.empty()) return Fail(400);
  if (chunked) {
    stage_ = Stage::kChunkSize;
  } else if (length.find_first_not_of('0') == std::string::npos) {
    stage_ = Stage::kDone;  // 没有正文，或长度为 0
    return true;
  } else {
    // 位数很多时直接视为过大，不转换，避免溢出。
    body_left_ = length.size() > 9 ? kMaxBody + 1 : std::stoul(length);
    if (body_left_ > kMaxBody) {
      request_.body_too_large = true;
      stage_ = Stage::kDone;
      return true;
    }
    stage_ = Stage::kBody;
  }
  wants_continue_ = expect == "100-continue" && pos_ == buffer_.size();
  return true;
}

bool RequestParser::ParseChunkSize(const std::string& line) {
  // 十六进制长度，后面可以有分号开头的扩展参数，忽略即可。
  const std::string digits = TrimBlank(line.substr(0, line.find(';')));
  if (digits.empty() ||
      digits.find_first_not_of("0123456789abcdefABCDEF") !=
          std::string::npos) {
    return Fail(400);
  }
  body_left_ =
      digits.size() > 7 ? kMaxBody + 1 : std::stoul(digits, nullptr, 16);
  if (request_.body.size() + body_left_ > kMaxBody) {
    request_.body_too_large = true;
    stage_ = Stage::kDone;
  } else {
    stage_ = body_left_ == 0 ? Stage::kTrailers : Stage::kChunkData;
  }
  return true;
}

}  // namespace http
}  // namespace ticketing
