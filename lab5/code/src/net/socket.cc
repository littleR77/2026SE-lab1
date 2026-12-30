// Copyright 2026 R
#include "net/socket.h"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <string>
#include <vector>

namespace ticketing {
namespace net {
namespace {

// Winsock 与 POSIX 套接字接口的差异集中在这里处理。
#ifdef _WIN32
using SocketLength = int;
using PollItem = WSAPOLLFD;
constexpr int kSendFlags = 0;
constexpr int kShutdownSend = SD_SEND;
void CloseRaw(SOCKET s) { closesocket(s); }
void SetBlocking(SOCKET s, bool blocking) {
  u_long nonblocking = blocking ? 0 : 1;
  ioctlsocket(s, FIONBIO, &nonblocking);
}
// 上一次收发失败是不是因为暂时没有数据或缓冲区已满。
bool ShouldRetry() { return WSAGetLastError() == WSAEWOULDBLOCK; }
void PollRaw(PollItem* items, size_t count, int timeout_ms) {
  WSAPoll(items, static_cast<ULONG>(count), timeout_ms);
}
#else
using SOCKET = int;
constexpr SOCKET INVALID_SOCKET = -1;
using SocketLength = socklen_t;
using PollItem = pollfd;
// 对方已断开时 send 不要触发 SIGPIPE 结束整个进程，而是返回错误。
constexpr int kSendFlags = MSG_NOSIGNAL;
constexpr int kShutdownSend = SHUT_WR;
void CloseRaw(SOCKET s) { close(s); }
void SetBlocking(SOCKET s, bool blocking) {
  const int flags = fcntl(s, F_GETFL, 0);
  fcntl(s, F_SETFL, blocking ? (flags & ~O_NONBLOCK) : (flags | O_NONBLOCK));
}
bool ShouldRetry() {
  return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR;
}
void PollRaw(PollItem* items, size_t count, int timeout_ms) {
  poll(items, static_cast<nfds_t>(count), timeout_ms);
}
#endif

SOCKET Raw(uintptr_t handle) { return static_cast<SOCKET>(handle); }

// 等待套接字可读或可写，返回是否在超时前就绪。
bool WaitReady(SOCKET s, bool for_write, int timeout_ms) {
  fd_set set;
  FD_ZERO(&set);
  FD_SET(s, &set);
  fd_set failed;
  FD_ZERO(&failed);
  FD_SET(s, &failed);
  timeval tv;
  tv.tv_sec = timeout_ms / 1000;
  tv.tv_usec = (timeout_ms % 1000) * 1000;
  const int nfds = static_cast<int>(s) + 1;  // Windows 忽略这个参数
  const int ready = for_write ? select(nfds, nullptr, &set, &failed, &tv)
                              : select(nfds, &set, nullptr, nullptr, &tv);
  return ready > 0 && FD_ISSET(s, &set);
}

}  // namespace

bool InitNetwork() {
#ifdef _WIN32
  static const bool ok = [] {
    WSADATA data;
    return WSAStartup(MAKEWORD(2, 2), &data) == 0;
  }();
  return ok;
#else
  return true;
#endif
}

Socket::~Socket() { Close(); }

Socket::Socket(Socket&& other) noexcept : handle_(other.handle_) {
  other.handle_ = kInvalid;
}

Socket& Socket::operator=(Socket&& other) noexcept {
  if (this != &other) {
    Close();
    handle_ = other.handle_;
    other.handle_ = kInvalid;
  }
  return *this;
}

void Socket::Close() {
  if (valid()) CloseRaw(Raw(handle_));
  handle_ = kInvalid;
}

Socket Socket::Connect(const std::string& host, int port, int timeout_ms,
                       std::string* error) {
  if (!InitNetwork()) {
    *error = "网络初始化失败";
    return Socket();
  }
  addrinfo hints = {};
  hints.ai_family = AF_UNSPEC;
  hints.ai_socktype = SOCK_STREAM;
  hints.ai_protocol = IPPROTO_TCP;
  addrinfo* found = nullptr;
  if (getaddrinfo(host.c_str(), std::to_string(port).c_str(), &hints,
                  &found) != 0) {
    *error = "找不到服务器 " + host;
    return Socket();
  }
  *error = "连接服务器超时";
  for (addrinfo* a = found; a != nullptr; a = a->ai_next) {
    SOCKET s = socket(a->ai_family, a->ai_socktype, a->ai_protocol);
    if (s == INVALID_SOCKET) continue;
    // 先切到非阻塞模式发起连接，再用 select 等待，从而控制超时。
    SetBlocking(s, false);
    connect(s, a->ai_addr, static_cast<SocketLength>(a->ai_addrlen));
    const bool ready = WaitReady(s, true, timeout_ms);
    int failed = 0;
    SocketLength length = sizeof(failed);
    getsockopt(s, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&failed),
               &length);
    if (ready && failed == 0) {
      SetBlocking(s, true);
      freeaddrinfo(found);
      Socket result(static_cast<uintptr_t>(s));
      result.SetTimeout(timeout_ms);
      error->clear();
      return result;
    }
    if (failed != 0) *error = "服务器拒绝连接（服务器程序没有运行？）";
    CloseRaw(s);
  }
  freeaddrinfo(found);
  return Socket();
}

Socket Socket::Listen(int port, std::string* error) {
  if (!InitNetwork()) {
    *error = "网络初始化失败";
    return Socket();
  }
  SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if (s == INVALID_SOCKET) {
    *error = "无法创建套接字";
    return Socket();
  }
#ifndef _WIN32
  // 服务器重启后立即复用端口，不必等旧连接超时。
  const int reuse = 1;
  setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
#endif
  sockaddr_in address = {};
  address.sin_family = AF_INET;
  address.sin_addr.s_addr = htonl(INADDR_ANY);
  address.sin_port = htons(static_cast<uint16_t>(port));
  if (bind(s, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0 ||
      listen(s, SOMAXCONN) != 0) {
    *error = "端口 " + std::to_string(port) + " 已被占用或无权使用";
    CloseRaw(s);
    return Socket();
  }
  return Socket(static_cast<uintptr_t>(s));
}

Socket Socket::Accept(int timeout_ms, std::string* peer) {
  if (!valid() || !WaitReady(Raw(handle_), false, timeout_ms)) return Socket();
  sockaddr_storage address = {};
  SocketLength length = sizeof(address);
  SOCKET s = accept(Raw(handle_), reinterpret_cast<sockaddr*>(&address),
                    &length);
  if (s == INVALID_SOCKET) return Socket();
  char text[INET6_ADDRSTRLEN] = "";
  if (address.ss_family == AF_INET) {
    const auto* v4 = reinterpret_cast<const sockaddr_in*>(&address);
    inet_ntop(AF_INET, &v4->sin_addr, text, sizeof(text));
  } else {
    const auto* v6 = reinterpret_cast<const sockaddr_in6*>(&address);
    inet_ntop(AF_INET6, &v6->sin6_addr, text, sizeof(text));
  }
  *peer = text;
  return Socket(static_cast<uintptr_t>(s));
}

void Socket::SetTimeout(int timeout_ms) {
  if (!valid()) return;
#ifdef _WIN32
  const DWORD value = static_cast<DWORD>(timeout_ms);
#else
  timeval value;
  value.tv_sec = timeout_ms / 1000;
  value.tv_usec = (timeout_ms % 1000) * 1000;
#endif
  setsockopt(Raw(handle_), SOL_SOCKET, SO_RCVTIMEO,
             reinterpret_cast<const char*>(&value), sizeof(value));
  setsockopt(Raw(handle_), SOL_SOCKET, SO_SNDTIMEO,
             reinterpret_cast<const char*>(&value), sizeof(value));
}

bool Socket::SendAll(const std::string& data) {
  size_t sent = 0;
  while (sent < data.size()) {
    const int chunk =
        static_cast<int>(std::min<size_t>(data.size() - sent, 64 * 1024));
    const auto n = send(Raw(handle_), data.data() + sent, chunk, kSendFlags);
    if (n <= 0) return false;
    sent += static_cast<size_t>(n);
  }
  return true;
}

bool Socket::ReceiveLine(std::string* line, size_t max) {
  line->clear();
  char c = 0;
  while (line->size() <= max) {
    if (recv(Raw(handle_), &c, 1, 0) != 1) return false;
    if (c == '\n') return true;
    line->push_back(c);
  }
  return false;
}

bool Socket::ReceiveExact(size_t size, std::string* data) {
  data->assign(size, '\0');
  size_t got = 0;
  while (got < size) {
    const int chunk =
        static_cast<int>(std::min<size_t>(size - got, 64 * 1024));
    const auto n = recv(Raw(handle_), &(*data)[got], chunk, 0);
    if (n <= 0) return false;
    got += static_cast<size_t>(n);
  }
  return true;
}

void Socket::SetNonBlocking() {
  if (valid()) SetBlocking(Raw(handle_), false);
}

IoResult Socket::ReceiveSome(size_t max, std::string* data) {
  data->assign(max, '\0');
  const auto n = recv(Raw(handle_), &(*data)[0], static_cast<int>(max), 0);
  data->resize(n > 0 ? static_cast<size_t>(n) : 0);
  if (n > 0) return IoResult::kOk;
  if (n < 0 && ShouldRetry()) return IoResult::kWait;
  return IoResult::kClosed;
}

IoResult Socket::SendSome(const std::string& data, size_t* offset) {
  const auto n = send(Raw(handle_), data.data() + *offset,
                      static_cast<int>(data.size() - *offset), kSendFlags);
  if (n >= 0) {
    *offset += static_cast<size_t>(n);
    return IoResult::kOk;
  }
  return ShouldRetry() ? IoResult::kWait : IoResult::kClosed;
}

void Socket::CloseSend() {
  if (valid()) shutdown(Raw(handle_), kShutdownSend);
}

void Socket::Wait(std::vector<WaitItem>* items, int timeout_ms) {
  std::vector<PollItem> raw(items->size());
  for (size_t i = 0; i < raw.size(); ++i) {
    raw[i].fd = Raw((*items)[i].socket->handle_);
    raw[i].events = (*items)[i].write ? POLLOUT : POLLIN;
    raw[i].revents = 0;
  }
  PollRaw(raw.data(), raw.size(), timeout_ms);
  for (size_t i = 0; i < raw.size(); ++i) {
    (*items)[i].ready = raw[i].revents != 0;
  }
}

bool SplitAddress(const std::string& address, int default_port,
                  std::string* host, int* port) {
  std::string text = address;
  while (!text.empty() && text.front() == ' ') text.erase(0, 1);
  while (!text.empty() && text.back() == ' ') text.pop_back();
  if (text.empty()) return false;
  int value = default_port;
  const size_t colon = text.rfind(':');
  if (colon != std::string::npos && text.find(':') == colon) {
    const std::string digits = text.substr(colon + 1);
    if (digits.empty() || digits.size() > 5 ||
        digits.find_first_not_of("0123456789") != std::string::npos) {
      return false;
    }
    value = std::atoi(digits.c_str());
    text.resize(colon);
  }
  if (text.empty() || value <= 0 || value > 65535) return false;
  *host = text;
  *port = value;
  return true;
}

}  // namespace net
}  // namespace ticketing
