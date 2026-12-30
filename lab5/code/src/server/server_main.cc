// Copyright 2026 R
// 服务器程序入口（控制台程序）。
//
// 用法：
//   ticketing_server.exe                    端口 7878，数据保存在 exe 旁的
//                                           server_data.txt
//   ticketing_server.exe --port <端口> --data <文件>
//
// 其他电脑上的客户端在登录页填写“这台电脑的地址:端口”即可连接。
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#else
#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <csignal>
#endif

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "common/file_util.h"
#include "net/protocol.h"
#include "net/socket.h"
#include "server/data_server.h"

namespace {

std::atomic<bool> g_stop{false};

// Ctrl+C 或关闭窗口：退出主循环。
#ifdef _WIN32
BOOL WINAPI OnConsoleEvent(DWORD) {
  g_stop = true;
  return TRUE;
}
#else
void OnSignal(int) { g_stop = true; }
#endif

#ifdef _WIN32
constexpr char kSeparator[] = "\\";
#else
constexpr char kSeparator[] = "/";
#endif

// 本机的 IPv4 地址，告诉使用者其他电脑应该连哪个地址。
std::vector<std::string> LocalAddresses() {
  std::vector<std::string> result;
  char name[256] = "";
  if (gethostname(name, sizeof(name)) != 0) return result;
  addrinfo hints = {};
  hints.ai_family = AF_INET;
  addrinfo* found = nullptr;
  if (getaddrinfo(name, nullptr, &hints, &found) != 0) return result;
  for (addrinfo* a = found; a != nullptr; a = a->ai_next) {
    char text[INET_ADDRSTRLEN] = "";
    const auto* v4 = reinterpret_cast<const sockaddr_in*>(a->ai_addr);
    inet_ntop(AF_INET, &v4->sin_addr, text, sizeof(text));
    result.push_back(text);
  }
  freeaddrinfo(found);
  return result;
}

}  // namespace

int main(int argc, char** argv) {
#ifdef _WIN32
  SetConsoleOutputCP(CP_UTF8);
  SetConsoleCtrlHandler(OnConsoleEvent, TRUE);
#else
  std::signal(SIGINT, OnSignal);
  std::signal(SIGTERM, OnSignal);
#endif
  int port = ticketing::net::kDefaultPort;
  std::string path =
      ticketing::ExecutableDir() + kSeparator + "server_data.txt";
  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    if (arg == "--port" && i + 1 < argc) {
      port = std::atoi(argv[++i]);
    } else if (arg == "--data" && i + 1 < argc) {
      path = argv[++i];
    }
  }
  if (!ticketing::net::InitNetwork()) {
    std::printf("网络初始化失败\n");
    return 1;
  }

  ticketing::server::DataServer server(path);
  const ticketing::Status opened = server.Open();
  if (!opened.ok()) {
    std::printf("无法打开数据：%s\n", opened.message().c_str());
    return 1;
  }
  std::printf("活动票务服务器（北京时间）。本机地址：\n");
  for (const std::string& address : LocalAddresses()) {
    std::printf("  %s:%d\n", address.c_str(), port);
  }
  std::printf("本机客户端可直接使用 127.0.0.1:%d。按 Ctrl+C 退出。\n", port);
  std::fflush(stdout);

  const ticketing::Status served = server.Serve(port, &g_stop);
  if (!served.ok()) {
    std::printf("服务器启动失败：%s\n", served.message().c_str());
    return 1;
  }
  std::printf("服务器已停止，数据已保存。\n");
  return 0;
}
