// Copyright 2026 R
// TCP 连接的最小封装（Winsock）。只提供本程序需要的功能：
// 连接、监听、收发整段数据，并且所有等待都有超时，不会卡死界面或服务器。
#ifndef NET_SOCKET_H_
#define NET_SOCKET_H_

#include <cstdint>
#include <string>

namespace ticketing {
namespace net {

// 进程内初始化一次网络库；可以重复调用。
bool InitNetwork();

class Socket {
 public:
  Socket() = default;
  ~Socket();
  Socket(Socket&& other) noexcept;
  Socket& operator=(Socket&& other) noexcept;
  Socket(const Socket&) = delete;
  Socket& operator=(const Socket&) = delete;

  bool valid() const { return handle_ != kInvalid; }
  void Close();

  // 连接 host:port，最多等待 timeout_ms 毫秒。
  static Socket Connect(const std::string& host, int port, int timeout_ms,
                        std::string* error);
  // 在本机所有网卡的 port 端口上监听。
  static Socket Listen(int port, std::string* error);
  // 等待新连接，超时返回无效的 Socket。peer 为对方地址。
  Socket Accept(int timeout_ms, std::string* peer);

  // 之后每次收发最多等待的时间。
  void SetTimeout(int timeout_ms);
  bool SendAll(const std::string& data);
  // 读到换行为止（不含换行），超过 max 字节视为失败。
  bool ReceiveLine(std::string* line, size_t max);
  // 恰好读 size 字节。
  bool ReceiveExact(size_t size, std::string* data);

 private:
  static constexpr uintptr_t kInvalid = ~static_cast<uintptr_t>(0);
  explicit Socket(uintptr_t handle) : handle_(handle) {}

  uintptr_t handle_ = kInvalid;
};

// 把 "host:port" 拆开；没写端口时使用 default_port。
bool SplitAddress(const std::string& address, int default_port,
                  std::string* host, int* port);

}  // namespace net
}  // namespace ticketing

#endif  // NET_SOCKET_H_
