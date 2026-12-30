// Copyright 2026 R
// HTTP 接口服务的入口。
//
// 用法：
//   ticketing_api [--port 8080] [--data /data/ticketing.txt]
//
// 初始化令牌从环境变量 COURSE_BOOTSTRAP_TOKEN 读取，不写入日志和数据文件。
#ifdef _WIN32
#include <windows.h>
#endif

#include <atomic>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <string>

#include "api/api_service.h"
#include "common/time_util.h"
#include "http/http_server.h"

namespace {

std::atomic<bool> g_stop{false};

void OnSignal(int) { g_stop = true; }

void Log(const std::string& text) {
  std::printf("[%s] %s\n",
              ticketing::FormatTime(ticketing::ChinaNow()).c_str(),
              text.c_str());
  std::fflush(stdout);
}

}  // namespace

int main(int argc, char** argv) {
#ifdef _WIN32
  SetConsoleOutputCP(CP_UTF8);
#endif
  // docker stop 会发送 SIGTERM。容器中的首个进程没有默认处理，必须自己注册。
  std::signal(SIGINT, OnSignal);
  std::signal(SIGTERM, OnSignal);

  int port = 8080;
  std::string path = "/data/ticketing.txt";
  for (int i = 1; i + 1 < argc; i += 2) {
    const std::string name = argv[i];
    if (name == "--port") {
      port = std::atoi(argv[i + 1]);
    } else if (name == "--data") {
      path = argv[i + 1];
    } else {
      std::fprintf(stderr, "未知参数 %s\n", argv[i]);
      return 2;
    }
  }

  const char* token = std::getenv("COURSE_BOOTSTRAP_TOKEN");
  ticketing::api::ApiService service(path, token == nullptr ? "" : token);
  const ticketing::Status opened = service.Open();
  if (!opened.ok()) {
    Log("数据文件暂时无法使用，就绪接口将返回 503：" + opened.message());
  } else if (service.system().accounts.initialized()) {
    Log("已打开数据文件 " + path);
  } else if (token == nullptr || token[0] == '\0') {
    Log("平台尚未初始化，且没有设置 COURSE_BOOTSTRAP_TOKEN，无法创建管理员");
  } else {
    Log("平台尚未初始化，等待 POST /v1/bootstrap 创建管理员");
  }

  // 每个请求记一行：方法、路径和状态码。不记录请求头、正文和查询参数，
  // 避免令牌和密码出现在日志里。
  ticketing::http::HttpServer server(
      [&service](const ticketing::http::Request& request) {
        const ticketing::http::Response response = service.Handle(request);
        Log(request.method + " " + request.path + " -> " +
            std::to_string(response.status));
        return response;
      });
  Log("开始监听 0.0.0.0:" + std::to_string(port));
  const ticketing::Status served =
      server.Serve(port, [&service] { service.Tick(); }, &g_stop);
  if (!served.ok()) {
    Log("服务启动失败：" + served.message());
    return 1;
  }
  Log("服务已停止，数据已保存");
  return 0;
}
