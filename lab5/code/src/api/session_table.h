// Copyright 2026 R
// 登录令牌。只保存在内存中，不写入数据文件；服务重启后需要重新登录。
#ifndef API_SESSION_TABLE_H_
#define API_SESSION_TABLE_H_

#include <string>
#include <unordered_map>

#include "domain/model.h"

namespace ticketing {
namespace api {

class SessionTable {
 public:
  // 给用户签发一个新令牌，每次都不同。
  std::string Create(Id user_id);
  // 令牌属于哪个用户；令牌无效时返回 0。
  Id Find(const std::string& token) const;
  void Remove(const std::string& token);
  // 让一个用户的全部令牌失效。
  void RemoveAllOf(Id user_id);

 private:
  std::unordered_map<std::string, Id> sessions_;
};

}  // namespace api
}  // namespace ticketing

#endif  // API_SESSION_TABLE_H_
