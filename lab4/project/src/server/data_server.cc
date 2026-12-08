// Copyright 2026 R
#include "server/data_server.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <random>
#include <string>

#include "common/file_util.h"
#include "common/time_util.h"
#include "net/socket.h"

namespace ticketing {
namespace server {
namespace {

// 每隔多久运行一次调度。
constexpr double kTickSeconds = 15.0;

void Log(const std::string& text) {
  std::printf("[%s] %s\n", FormatTime(ChinaNow()).c_str(), text.c_str());
  std::fflush(stdout);
}

// 版本号从启动时刻的毫秒数开始，服务器重启后也只会变大，
// 客户端据此判断手里的数据是否过时。
// 版本号只用来判断“是否相同”。取启动时刻的毫秒数再拼上随机数，
// 保证重启后（即使在同一毫秒内）也不会和客户端手里的旧版本号相同。
int64_t InitialVersion() {
  const int64_t ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                         std::chrono::system_clock::now().time_since_epoch())
                         .count();
  std::random_device random;
  return ms * 1024 + static_cast<int64_t>(random() % 1024);
}

}  // namespace

DataServer::DataServer(const std::string& data_path)
    : system_(ChinaNow()), path_(data_path), version_(InitialVersion()) {}

Status DataServer::Open() {
  if (FileExists(path_)) {
    const Status loaded = system_.store.Load(path_);
    if (!loaded.ok()) return loaded;
    Log("读取数据文件 " + path_);
  } else {
    system_.clock.Set(ChinaNow());
    system_.Seed();
    Log("数据文件不存在，已按今天的日期写入演示数据：" + path_);
  }
  system_.clock.Set(ChinaNow());
  system_.scheduler.RunDue();
  system_.store.data().clock_now = system_.clock.Now();
  const Status saved = system_.store.Save(path_);
  if (!saved.ok()) return saved;
  text_ = system_.store.Serialize();
  return Status::Ok();
}

void DataServer::Publish(const std::string& reason) {
  ++version_;
  system_.store.data().clock_now = ChinaNow();
  text_ = system_.store.Serialize();
  const Status saved = system_.store.Save(path_);
  Log(reason + "，数据版本 " + std::to_string(version_) +
      (saved.ok() ? "" : "（" + saved.message() + "）"));
}

void DataServer::Tick() {
  system_.clock.Set(ChinaNow());
  system_.store.ClearDirty();
  const SchedulerReport r = system_.scheduler.RunDue();
  if (!system_.store.dirty()) return;
  Publish("定时处理：候补失效 " + std::to_string(r.expired) + "，缺席 " +
          std::to_string(r.absent) + "，活动结束 " + std::to_string(r.ended) +
          "，修改申请失效 " + std::to_string(r.changes_expired));
}

net::Packet DataServer::Handle(const net::Packet& request,
                               const std::string& peer) {
  if (request.command == "GET") {
    if (request.version == version_) return net::Packet{"SAME", version_, ""};
    return net::Packet{"DATA", version_, text_};
  }
  if (request.command == "PUT") {
    if (request.version != version_) {
      // 客户端基于旧数据修改：返回最新数据，由客户端重做。
      Log(peer + " 的修改基于旧数据，已让其重做");
      return net::Packet{"CONFLICT", version_, text_};
    }
    // 先在临时副本上检查格式，确认无误再替换。
    Store incoming;
    const Status parsed = incoming.Parse(request.body);
    if (!parsed.ok()) {
      return net::Packet{"ERROR", version_,
                         "数据无法解析：" + parsed.message()};
    }
    const size_t old_logs = system_.store.data().logs.size();
    system_.store.data() = incoming.data();
    // 把这次修改新增的操作日志打印出来，方便在服务器窗口看到谁做了什么。
    const auto& logs = system_.store.data().logs;
    std::string what;
    for (size_t i = old_logs; i < logs.size(); ++i) {
      what += "；" + logs[i].actor_name + " " + logs[i].action + " " +
              logs[i].target;
    }
    Publish(peer + " 上传修改" + what);
    return net::Packet{"OK", version_, ""};
  }
  return net::Packet{"ERROR", version_, "未知命令 " + request.command};
}

Status DataServer::Serve(int port, const std::atomic<bool>* stop) {
  std::string error;
  net::Socket listener = net::Socket::Listen(port, &error);
  if (!listener.valid()) return Status::Error(error);
  Log("开始在端口 " + std::to_string(port) + " 上等待客户端连接");
  auto last_tick = std::chrono::steady_clock::now();
  while (!*stop) {
    std::string peer;
    net::Socket client = listener.Accept(500, &peer);
    if (client.valid()) {
      client.SetTimeout(5000);
      net::Packet request;
      if (net::ReceivePacket(&client, &request)) {
        net::SendPacket(&client, Handle(request, peer));
      }
    }
    const auto now = std::chrono::steady_clock::now();
    if (std::chrono::duration<double>(now - last_tick).count() >=
        kTickSeconds) {
      last_tick = now;
      Tick();
    }
  }
  return Status::Ok();
}

}  // namespace server
}  // namespace ticketing
