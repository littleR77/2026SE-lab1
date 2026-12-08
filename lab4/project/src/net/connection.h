// Copyright 2026 R
// 客户端与服务器的数据同步。
//
// 服务器保存唯一一份公共数据，每次修改后版本号加一。客户端在本地保留
// 一份副本：界面直接读本地副本；后台线程每秒询问一次服务器，有新版本
// 就取回，在下一帧开始时替换本地副本。
//
// 修改采用“乐观并发”：在本地副本上执行业务操作，把结果连同所基于的
// 版本号一起上传；如果这期间别人先改了数据，服务器拒绝并返回最新数据，
// 客户端在最新数据上重做一次同样的操作。这样业务规则只写一份（复用
// service 层），两个人同时抢最后一张票时也只有一个人能成功。
#ifndef NET_CONNECTION_H_
#define NET_CONNECTION_H_

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

#include "common/status.h"
#include "data/store.h"
#include "net/protocol.h"

namespace ticketing {
namespace net {

class Connection {
 public:
  explicit Connection(const std::string& address);
  ~Connection();
  Connection(const Connection&) = delete;
  Connection& operator=(const Connection&) = delete;

  // 启动后台同步线程。
  void Start();

  // 服务器地址 "host:port"。修改后立即重新连接。
  std::string address() const;
  bool SetAddress(const std::string& address);

  // 最近一次和服务器通信是否成功，以及失败原因。
  bool connected() const { return connected_; }
  std::string last_error() const;
  // 是否已经取到过服务器数据。
  bool synced() const { return version_ != 0; }

  // 以下只在界面线程调用。
  // 把后台取到的新数据装入 store，返回是否有更新。
  bool ApplyUpdates(Store* store);
  // 立即向服务器取一次全部数据。
  Status SyncNow(Store* store);
  // 在最新数据上执行 op，有修改就上传；与别人的修改冲突时重做。
  // 网络失败时撤销本地修改。op 可能被执行多次，不能有其他副作用。
  Status Commit(Store* store, const std::function<Status()>& op);

 private:
  // 发送一个请求并等待应答。
  bool Exchange(const Packet& request, Packet* reply);
  void PollLoop();
  void SetError(const std::string& error);

  mutable std::mutex mutex_;
  std::condition_variable wake_;
  std::string host_;
  int port_ = kDefaultPort;
  std::string error_;
  bool poke_ = false;  // 地址变了，后台线程立即重新询问

  std::atomic<bool> connected_{false};
  std::atomic<bool> stop_{false};
  std::atomic<int64_t> version_{0};  // 本地副本对应的服务器版本

  // 后台线程取到、尚未装入的数据，以及取的时候本地是哪个版本。
  std::string pending_;
  int64_t pending_version_ = 0;
  int64_t pending_base_ = 0;
  bool has_pending_ = false;

  std::thread poller_;
};

}  // namespace net
}  // namespace ticketing

#endif  // NET_CONNECTION_H_
