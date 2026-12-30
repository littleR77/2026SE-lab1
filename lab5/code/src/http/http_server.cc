// Copyright 2026 R
#include "http/http_server.h"

#include <chrono>
#include <iterator>
#include <list>
#include <string>
#include <utility>
#include <vector>

#include "common/json.h"
#include "http/request_parser.h"
#include "net/socket.h"

namespace ticketing {
namespace http {
namespace {

using SteadyClock = std::chrono::steady_clock;
using std::chrono::seconds;

// 同时维护的连接数上限，超出的连接在系统队列中等待。
constexpr size_t kMaxConnections = 512;
// 收完整个请求、发完整个响应，以及等待客户端断开的时间上限。
constexpr seconds kReadTimeout(15);
constexpr seconds kWriteTimeout(15);
constexpr seconds kDrainTimeout(5);
constexpr seconds kTickInterval(15);

// 报文本身有误时的响应，此时还没有进入业务处理。
Response ProtocolError(int status) {
  const char* code = "BAD_REQUEST";
  const char* message = "HTTP 报文格式不正确";
  if (status == 414) {
    code = "URI_TOO_LONG";
    message = "请求地址过长";
  } else if (status == 431) {
    code = "HEADERS_TOO_LARGE";
    message = "请求头过长";
  } else if (status == 501) {
    code = "NOT_IMPLEMENTED";
    message = "只支持 chunked 传输编码";
  } else if (status == 505) {
    code = "HTTP_VERSION_NOT_SUPPORTED";
    message = "只支持 HTTP/1.0 和 HTTP/1.1";
  }
  Response response;
  response.status = status;
  response.body = "{\"code\":" + JsonQuote(code) +
                  ",\"message\":" + JsonQuote(message) + "}";
  return response;
}

}  // namespace

struct HttpServer::Connection {
  // 收请求 -> 发响应 -> 等客户端断开。
  enum class Phase { kReading, kWriting, kDraining };

  explicit Connection(net::Socket accepted)
      : socket(std::move(accepted)),
        deadline(SteadyClock::now() + kReadTimeout) {}

  net::Socket socket;
  RequestParser parser;
  Phase phase = Phase::kReading;
  SteadyClock::time_point deadline;  // 当前阶段必须在此之前完成
  std::string out;                   // 要发送的响应
  size_t sent = 0;                   // 已经发送的字节数
};

bool HttpServer::Advance(Connection* connection) {
  return connection->phase == Connection::Phase::kWriting
             ? Write(connection)
             : Read(connection);
}

bool HttpServer::Read(Connection* connection) {
  std::string data;
  // 每次最多读几块就让出，避免一个连接占用过久。
  for (int i = 0; i < 16; ++i) {
    const net::IoResult result =
        connection->socket.ReceiveSome(16 * 1024, &data);
    if (result == net::IoResult::kWait) return true;
    if (result == net::IoResult::kClosed) return false;
    if (connection->phase == Connection::Phase::kDraining) continue;

    RequestParser& parser = connection->parser;
    const RequestParser::State state = parser.Feed(data);
    if (state == RequestParser::State::kReading) {
      if (parser.TakeContinue()) {
        size_t offset = 0;
        connection->socket.SendSome("HTTP/1.1 100 Continue\r\n\r\n", &offset);
      }
      continue;
    }
    const Request& request = parser.request();
    const Response response = state == RequestParser::State::kDone
                                  ? handler_(request)
                                  : ProtocolError(parser.error_status());
    connection->out = response.Serialize(request.method != "HEAD");
    connection->phase = Connection::Phase::kWriting;
    connection->deadline = SteadyClock::now() + kWriteTimeout;
    return Write(connection);
  }
  return true;
}

bool HttpServer::Write(Connection* connection) {
  if (connection->socket.SendSome(connection->out, &connection->sent) ==
      net::IoResult::kClosed) {
    return false;
  }
  if (connection->sent < connection->out.size()) return true;
  // 发完后先只关闭发送方向，等客户端读完并断开。如果直接关闭，而请求还有
  // 没读取的内容（例如过大的正文），系统会重置连接，客户端可能收不到响应。
  connection->socket.CloseSend();
  connection->phase = Connection::Phase::kDraining;
  connection->deadline = SteadyClock::now() + kDrainTimeout;
  return true;
}

Status HttpServer::Serve(int port, const std::function<void()>& tick,
                         const std::atomic<bool>* stop) {
  std::string error;
  net::Socket listener = net::Socket::Listen(port, &error);
  if (!listener.valid()) return Status::Error(error);
  listener.SetNonBlocking();

  std::list<Connection> connections;
  SteadyClock::time_point last_tick = SteadyClock::now();
  while (!*stop) {
    std::vector<net::WaitItem> items;
    for (const Connection& connection : connections) {
      items.push_back({&connection.socket,
                       connection.phase == Connection::Phase::kWriting,
                       false});
    }
    const bool accepting = connections.size() < kMaxConnections;
    if (accepting) items.push_back({&listener, false, false});
    net::Socket::Wait(&items, 500);

    const SteadyClock::time_point now = SteadyClock::now();
    size_t index = 0;
    for (auto it = connections.begin(); it != connections.end(); ++index) {
      // 超时一律关闭，即使对方还在一点一点地发送。
      bool open = now < it->deadline;
      if (open && items[index].ready) open = Advance(&*it);
      it = open ? std::next(it) : connections.erase(it);
    }
    while (accepting && items.back().ready &&
           connections.size() < kMaxConnections) {
      std::string peer;
      net::Socket client = listener.Accept(0, &peer);
      if (!client.valid()) break;
      client.SetNonBlocking();
      connections.emplace_back(std::move(client));
    }
    if (now - last_tick >= kTickInterval) {
      last_tick = now;
      tick();
    }
  }
  return Status::Ok();
}

}  // namespace http
}  // namespace ticketing
