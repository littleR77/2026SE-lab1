// Copyright 2026 R
#include "net/connection.h"

#include <chrono>
#include <string>
#include <utility>

namespace ticketing {
namespace net {
namespace {

constexpr int kTimeoutMs = 4000;
constexpr int kPollIntervalMs = 1000;
// 连续冲突的重做上限；超过说明大家正在同时修改，请用户稍后再试。
constexpr int kMaxAttempts = 5;

}  // namespace

Connection::Connection(const std::string& address) {
  if (!SetAddress(address)) SetAddress(kDefaultServer);
}

Connection::~Connection() {
  stop_ = true;
  wake_.notify_all();
  if (poller_.joinable()) poller_.join();
}

void Connection::Start() {
  if (!poller_.joinable()) poller_ = std::thread(&Connection::PollLoop, this);
}

std::string Connection::address() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return host_ + ":" + std::to_string(port_);
}

bool Connection::SetAddress(const std::string& address) {
  std::string host;
  int port = 0;
  if (!SplitAddress(address, kDefaultPort, &host, &port)) return false;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    host_ = host;
    port_ = port;
    error_.clear();
    poke_ = true;
    // 旧服务器上取到、还没装入的数据作废。
    pending_.clear();
    has_pending_ = false;
  }
  connected_ = false;
  wake_.notify_all();
  return true;
}

std::string Connection::last_error() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return error_;
}

void Connection::SetError(const std::string& error) {
  std::lock_guard<std::mutex> lock(mutex_);
  error_ = error;
}

bool Connection::Exchange(const Packet& request, Packet* reply) {
  std::string host;
  int port = 0;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    host = host_;
    port = port_;
  }
  std::string error;
  Socket socket = Socket::Connect(host, port, kTimeoutMs, &error);
  if (!socket.valid()) {
    SetError(error);
    connected_ = false;
    return false;
  }
  if (!SendPacket(&socket, request) || !ReceivePacket(&socket, reply)) {
    SetError("和服务器的通信中断");
    connected_ = false;
    return false;
  }
  if (reply->command == "ERROR") {
    SetError("服务器：" + reply->body);
    connected_ = true;
    return false;
  }
  SetError("");
  connected_ = true;
  return true;
}

void Connection::PollLoop() {
  while (!stop_) {
    // 记下这次询问基于哪个本地版本：取回期间界面线程若已提交过修改，
    // 这份数据就过时了，装入时丢弃（不能用版本号大小判断新旧，
    // 服务器重启或时钟回拨后版本号可能变小）。
    const int64_t known = version_;
    Packet reply;
    if (Exchange(Packet{"GET", known, ""}, &reply) &&
        reply.command == "DATA") {
      std::lock_guard<std::mutex> lock(mutex_);
      pending_ = std::move(reply.body);
      pending_version_ = reply.version;
      pending_base_ = known;
      has_pending_ = true;
    }
    // 断线时每秒重试；SetAddress 和析构会提前唤醒。
    std::unique_lock<std::mutex> lock(mutex_);
    wake_.wait_for(lock, std::chrono::milliseconds(kPollIntervalMs),
                   [this] { return stop_.load() || poke_; });
    poke_ = false;
  }
}

bool Connection::ApplyUpdates(Store* store) {
  std::string data;
  int64_t version = 0;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!has_pending_) return false;
    has_pending_ = false;
    if (pending_base_ != version_) {
      pending_.clear();  // 取回之后本地已经变过，丢弃
      return false;
    }
    data = std::move(pending_);
    version = pending_version_;
    pending_.clear();
  }
  if (!store->Parse(data).ok()) {
    SetError("服务器数据格式不正确");
    return false;
  }
  version_ = version;
  return true;
}

Status Connection::SyncNow(Store* store) {
  Packet reply;
  // 版本 0 表示本地什么都没有，服务器一定会返回全部数据。
  if (!Exchange(Packet{"GET", 0, ""}, &reply) || reply.command != "DATA") {
    return Status::Error("无法连接服务器：" + last_error());
  }
  const Status parsed = store->Parse(reply.body);
  if (!parsed.ok()) return parsed;
  version_ = reply.version;
  return Status::Ok("已连接服务器");
}

Status Connection::Commit(Store* store, const std::function<Status()>& op) {
  if (!synced()) return Status::Error("尚未连接服务器，请稍候");
  for (int attempt = 0; attempt < kMaxAttempts; ++attempt) {
    const Data before = store->data();
    store->ClearDirty();
    const Status result = op();
    if (!store->dirty()) return result;  // 没有修改数据，无需上传

    Packet reply;
    if (!Exchange(Packet{"PUT", version_, store->Serialize()}, &reply)) {
      store->data() = before;
      store->ClearDirty();
      return Status::Error("网络异常，操作没有保存：" + last_error());
    }
    if (reply.command == "OK") {
      version_ = reply.version;
      store->ClearDirty();
      return result;
    }
    if (reply.command != "CONFLICT" || !store->Parse(reply.body).ok()) {
      store->data() = before;
      store->ClearDirty();
      return Status::Error("服务器返回了无法识别的应答");
    }
    // 别人先修改了数据：已换成最新数据，重做一次。
    version_ = reply.version;
  }
  return Status::Error("其他用户正在同时修改，请稍后重试");
}

}  // namespace net
}  // namespace ticketing
