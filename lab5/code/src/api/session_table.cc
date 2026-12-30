// Copyright 2026 R
#include "api/session_table.h"

#include <cstdio>
#include <iterator>
#include <random>
#include <string>

namespace ticketing {
namespace api {

std::string SessionTable::Create(Id user_id) {
  // 256 位随机数，直接取自系统的随机源，不能用可预测的伪随机数。
  std::random_device random;
  std::string token;
  for (int i = 0; i < 8; ++i) {
    char part[9];
    snprintf(part, sizeof(part), "%08x", random());
    token += part;
  }
  sessions_[token] = user_id;
  return token;
}

Id SessionTable::Find(const std::string& token) const {
  const auto it = sessions_.find(token);
  return it == sessions_.end() ? 0 : it->second;
}

void SessionTable::Remove(const std::string& token) { sessions_.erase(token); }

void SessionTable::RemoveAllOf(Id user_id) {
  for (auto it = sessions_.begin(); it != sessions_.end();) {
    it = it->second == user_id ? sessions_.erase(it) : std::next(it);
  }
}

}  // namespace api
}  // namespace ticketing
