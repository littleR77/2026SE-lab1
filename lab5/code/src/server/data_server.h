// Copyright 2026 R
// 在线服务器：保存唯一一份公共数据，处理客户端的取数据和上传请求，
// 并按北京时间定时运行调度（报名截止、缺席、活动结束等）。
#ifndef SERVER_DATA_SERVER_H_
#define SERVER_DATA_SERVER_H_

#include <atomic>
#include <cstdint>
#include <string>

#include "common/status.h"
#include "net/protocol.h"
#include "service/system.h"

namespace ticketing {
namespace server {

class DataServer {
 public:
  explicit DataServer(const std::string& data_path);

  // 读取数据文件；文件不存在时按今天的日期写入演示数据。
  Status Open();
  // 在 port 上监听并一直处理请求，直到 stop 变为 true。
  Status Serve(int port, const std::atomic<bool>* stop);

  // 处理一个请求（单独拿出来，便于测试）。
  net::Packet Handle(const net::Packet& request, const std::string& peer);
  // 把时钟设为北京时间并运行调度；数据有变化时版本加一并保存。
  void Tick();

  int64_t version() const { return version_; }
  System& system() { return system_; }

 private:
  // 数据变化后：版本加一，更新缓存的文本并写入文件。
  void Publish(const std::string& reason);

  System system_;
  std::string path_;
  int64_t version_ = 0;
  std::string text_;  // 当前数据的文本，GET 时直接发送
};

}  // namespace server
}  // namespace ticketing

#endif  // SERVER_DATA_SERVER_H_
