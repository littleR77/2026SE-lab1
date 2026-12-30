// Copyright 2026 R
// 实验五的公共 HTTP 接口：8 个账号操作和 5 个业务记录操作。
//
// 这一层只负责协议：认证、检查请求格式、把业务结果翻译成状态码。
// 业务规则都在 service/ 中，和桌面客户端用的是同一份代码。
// 业务记录对应“票种”，value 对应票价（分）。
#ifndef API_API_SERVICE_H_
#define API_API_SERVICE_H_

#include <functional>
#include <string>
#include <vector>

#include "api/session_table.h"
#include "common/json.h"
#include "common/status.h"
#include "common/time_util.h"
#include "http/message.h"
#include "service/system.h"

namespace ticketing {
namespace api {

class ApiService {
 public:
  // bootstrap_token 为初始化令牌；为空时任何人都不能初始化。
  ApiService(const std::string& data_path, const std::string& bootstrap_token)
      : system_(ChinaNow()), path_(data_path),
        bootstrap_token_(bootstrap_token) {}

  // 打开数据文件；不存在时写入一份没有任何账号的空数据。
  // 失败时可以继续提供服务：每次请求都会重试，成功之前一律返回 503。
  Status Open();

  // 处理一个请求。
  http::Response Handle(const http::Request& request);

  // 运行定时调度（报名截止、场次结束等），有变化时保存。
  void Tick();

  System& system() { return system_; }

 private:
  // 一次请求的上下文。
  struct Call {
    const http::Request& request;
    std::string id;     // 路径中的编号，没有时为空
    Actor actor;        // 通过认证的操作者
    std::string token;  // 操作者使用的令牌
  };
  using Handler = http::Response (ApiService::*)(const Call& call);
  // 谁可以调用。初始化接口自己检查初始化令牌，也算 kAnyone。
  enum class Access { kAnyone, kUser, kAdmin };
  struct Route {
    const char* method;
    const char* path;  // "{id}" 匹配任意一段
    Access access;
    Handler handler;
  };
  static const std::vector<Route>& Routes();

  // 账号操作。
  http::Response GetReady(const Call& call);
  http::Response Bootstrap(const Call& call);
  http::Response RegisterAccount(const Call& call);
  http::Response ListAccounts(const Call& call);
  http::Response UpdateAccess(const Call& call);
  http::Response Login(const Call& call);
  http::Response Logout(const Call& call);
  http::Response GetMe(const Call& call);
  // 业务记录操作。
  http::Response CreateItem(const Call& call);
  http::Response ReadItems(const Call& call);
  http::Response UpdateItem(const Call& call);
  http::Response DeleteItem(const Call& call);

  // 检查登录令牌，通过后填写 actor 和 token。
  bool Authenticate(Call* call) const;
  std::string AccountJson(Id user_id) const;
  // 新增一个票种。只给出票价，活动、场次、名称和名额使用默认值。
  Status AddDefaultTicketType(const Actor& actor, int price, Id* out_id);
  // 执行一次写操作。业务成功并且已经写入磁盘才算成功，否则数据恢复原样。
  Status Write(const std::function<Status()>& action);

  System system_;
  SessionTable sessions_;
  std::string path_;
  std::string bootstrap_token_;
  bool opened_ = false;      // 数据文件已经成功打开
  bool storage_ok_ = false;  // 最近一次写磁盘是否成功
};

}  // namespace api
}  // namespace ticketing

#endif  // API_API_SERVICE_H_
