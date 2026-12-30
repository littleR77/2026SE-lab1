// Copyright 2026 R
#include "service/account_service.h"

#include <cstdio>
#include <string>
#include <vector>

#include "common/text_util.h"

namespace ticketing {
namespace {

// 初始管理员的显示名，由公共接口约定规定。
constexpr char kInitialAdminName[] = "课程业务管理员";

}  // namespace

bool AccountService::IsValidUsername(const std::string& text) {
  if (text.size() < 3 || text.size() > 32) return false;
  if (text[0] < 'a' || text[0] > 'z') return false;
  for (const char c : text) {
    const bool letter = c >= 'a' && c <= 'z';
    const bool digit = c >= '0' && c <= '9';
    if (!letter && !digit && c != '_' && c != '.' && c != '-') return false;
  }
  return true;
}

bool AccountService::IsValidPassword(const std::string& text) {
  const int length = CountScalars(text);
  return length >= 8 && length <= 128;
}

bool AccountService::IsValidDisplayName(const std::string& text) {
  const int length = CountScalars(text);
  if (length < 1 || length > 80) return false;
  bool visible = false;
  for (const char c : text) {
    const unsigned char byte = static_cast<unsigned char>(c);
    if (byte < 0x20 || byte == 0x7F) return false;
    if (c != ' ') visible = true;
  }
  return visible;
}

Status AccountService::Bootstrap(const std::string& account,
                                 const std::string& password, Id* out_id) {
  if (initialized() || !store_->data().users.empty()) {
    return Status::Error(StatusCode::kConflict, "平台已经初始化");
  }
  // 账号和“已初始化”标记在同一事务中写入，不会只成功一半。
  Transaction tx(store_);
  Id id = 0;
  const Status created =
      Register(account, kInitialAdminName, password, Role::kAdmin, &id);
  if (!created.ok()) return created;
  store_->data().initial_admin = id;
  tx.Commit();
  if (out_id != nullptr) *out_id = id;
  return Status::Ok("初始管理员已创建");
}

std::string AccountService::HashPassword(const std::string& account,
                                         const std::string& password) {
  // FNV-1a 64 位，以账号作盐并迭代多轮。仅用于课程演示，
  // 真实系统应使用 bcrypt、Argon2 等专门的密码哈希算法。
  uint64_t hash = 1469598103934665603ULL;
  const std::string salted = account + ":" + password;
  for (int round = 0; round < 1000; ++round) {
    for (const char c : salted) {
      hash ^= static_cast<unsigned char>(c);
      hash *= 1099511628211ULL;
    }
  }
  char buffer[17];
  snprintf(buffer, sizeof(buffer), "%016llx",
           static_cast<unsigned long long>(hash));  // NOLINT(runtime/int)
  return buffer;
}

Status AccountService::Register(const std::string& account,
                                 const std::string& display_name,
                                 const std::string& password, Role role,
                                 Id* out_id) {
  if (!IsValidUsername(account)) {
    return Status::Error(
        StatusCode::kInvalid,
        "账号须为 3～32 位小写字母、数字或 _ . -，并以小写字母开头");
  }
  if (!IsValidDisplayName(display_name)) {
    return Status::Error(StatusCode::kInvalid,
                         "昵称须为 1～80 个字，不能全是空格");
  }
  if (!IsValidPassword(password)) {
    return Status::Error(StatusCode::kInvalid, "密码须为 8～128 位");
  }
  if (role == Role::kGuest) {
    return Status::Error(StatusCode::kInvalid, "不能注册游客账号");
  }
  if (store_->FindUserByAccount(account) != nullptr) {
    return Status::Error(StatusCode::kConflict, "该账号已被注册");
  }
  User user;
  user.id = store_->NextId();
  user.account = account;
  user.display_name = display_name;
  user.password_hash = HashPassword(account, password);
  user.role = role;
  store_->data().users.push_back(user);
  store_->MarkDirty();
  if (out_id != nullptr) *out_id = user.id;
  audit_->Record(Actor{user.id, role}, "注册账号", "用户 " + account, 0,
                 "成功");
  return Status::Ok("注册成功");
}

Status AccountService::Login(const std::string& account,
                             const std::string& password, Actor* out) {
  const User* user = store_->FindUserByAccount(account);
  if (user == nullptr || user->status != AccountStatus::kActive ||
      user->password_hash != HashPassword(account, password)) {
    return Status::Error("账号或密码错误");
  }
  out->user_id = user->id;
  out->role = user->role;
  return Status::Ok("登录成功");
}

bool AccountService::IsProtected(const Actor& actor, Id user_id) const {
  return user_id != 0 && (user_id == actor.user_id ||
                          user_id == store_->data().initial_admin);
}

Status AccountService::UpdateAccess(const Actor& actor, Id user_id, Role role,
                                    AccountStatus status, bool* changed) {
  *changed = false;
  if (actor.role != Role::kAdmin) {
    return Status::Error(StatusCode::kForbidden,
                         "只有管理员可以修改账号权限");
  }
  if (IsProtected(actor, user_id)) {
    return Status::Error(StatusCode::kForbidden,
                         "不能修改本人或初始管理员的权限");
  }
  if (role == Role::kGuest) {
    return Status::Error(StatusCode::kInvalid, "不能设为游客");
  }
  User* user = store_->FindUser(user_id);
  if (user == nullptr) {
    return Status::Error(StatusCode::kNotFound, "账号不存在");
  }
  if (user->role == role && user->status == status) {
    return Status::Ok("没有变化");
  }
  user->role = role;
  user->status = status;
  store_->MarkDirty();
  audit_->Record(actor, "修改账号权限", "用户 " + user->account, 0,
                 std::string(RoleName(role)) +
                     (status == AccountStatus::kActive ? " · 启用"
                                                       : " · 停用"));
  *changed = true;
  return Status::Ok("权限已修改");
}

const User* AccountService::FindUser(Id id) const {
  return store_->FindUser(id);
}

std::string AccountService::NameOf(Id id) const {
  const User* user = store_->FindUser(id);
  return user == nullptr ? "游客" : user->display_name;
}

std::vector<const User*> AccountService::ListByRole(Role role) const {
  std::vector<const User*> result;
  for (const User& user : store_->data().users) {
    if (user.role == role) result.push_back(&user);
  }
  return result;
}

bool IsOrganizerOf(const Actor& actor, const Activity& activity) {
  return actor.role == Role::kOrganizer &&
         actor.user_id == activity.organizer_id;
}

bool CanManage(const Actor& actor, const Activity& activity) {
  return actor.role == Role::kAdmin || IsOrganizerOf(actor, activity);
}

bool CanView(const Actor& actor, const Activity& activity) {
  if (activity.status == ActivityStatus::kDraft ||
      activity.status == ActivityStatus::kPending) {
    return CanManage(actor, activity);
  }
  return true;
}

}  // namespace ticketing
