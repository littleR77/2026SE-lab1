// Copyright 2026 R
// HTTP 服务器：一个线程同时维护很多连接，请求逐个处理。
//
// 业务数据保存在内存中，逐个处理保证两个同时到达的请求不会交错执行，
// 例如同时注册同一用户名时恰好一个成功，因此不需要加锁。
// 慢速或空闲的连接只占用一个套接字，不会挡住其他请求。
#ifndef HTTP_HTTP_SERVER_H_
#define HTTP_HTTP_SERVER_H_

#include <atomic>
#include <functional>
#include <utility>

#include "common/status.h"
#include "http/message.h"

namespace ticketing {
namespace http {

class HttpServer {
 public:
  using Handler = std::function<Response(const Request&)>;

  // 每收到一个完整请求就调用一次 handler，返回值作为响应。
  explicit HttpServer(Handler handler) : handler_(std::move(handler)) {}

  // 在 port 上提供服务，直到 *stop 变为 true。端口被占用时返回错误。
  // tick 大约每 15 秒调用一次，用来执行定时任务。
  Status Serve(int port, const std::function<void()>& tick,
               const std::atomic<bool>* stop);

 private:
  struct Connection;

  // 连接就绪后收发数据。返回 false 表示应关闭连接。
  bool Advance(Connection* connection);
  bool Read(Connection* connection);
  bool Write(Connection* connection);

  Handler handler_;
};

}  // namespace http
}  // namespace ticketing

#endif  // HTTP_HTTP_SERVER_H_
