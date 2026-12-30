// Copyright 2026 R
// M1 账户与权限：注册、登录、密码哈希和对象级权限判断（REQ-001、REQ-024）。
#ifndef SERVICE_ACCOUNT_SERVICE_H_
#define SERVICE_ACCOUNT_SERVICE_H_

#include <string>
#include <vector>

#include "common/status.h"
#include "data/store.h"
#include "domain/model.h"
#include "service/audit_log.h"

namespace ticketing {

class AccountService {
 public:
  AccountService(Store* store, AuditLog* audit)
      : store_(store), audit_(audit) {}

  // 账号、密码和显示名的规则，与实验五的公共接口约定一致，
  // 桌面界面和 HTTP 接口共用。
  // 账号：3～32 位，以小写字母开头，其余为小写字母、数字或 _ . -。
  static bool IsValidUsername(const std::string& text);
  // 密码：8～128 个字符（按 Unicode 标量计数），内容不限。
  static bool IsValidPassword(const std::string& text);
  // 显示名：1～80 个字符，不能全是空格，不能有控制字符。
  static bool IsValidDisplayName(const std::string& text);

  // 平台是否已经有初始管理员。
  bool initialized() const { return store_->data().initial_admin != 0; }
  // 创建初始管理员，同时记下“已初始化”。
  // 前置条件：还没有初始化，也没有任何账号；账号和密码合规。
  Status Bootstrap(const std::string& account, const std::string& password,
                   Id* out_id);

  // 注册账号。自行注册的账号只能是参与者；平台创建其他角色时 role 可指定。
  // 前置条件：账号、密码和显示名合规，账号未被占用（停用的账号也算占用）。
  // 结果：成功时 *out_id 为新用户编号，密码只保存哈希。
  Status Register(const std::string& account, const std::string& display_name,
                  const std::string& password, Role role, Id* out_id);

  // 登录。账号不存在、密码错误或账号已停用时返回同一条错误，
  // 不泄露账号是否存在。
  Status Login(const std::string& account, const std::string& password,
               Actor* out);

  // 初始管理员和操作者本人的权限不能修改，避免平台失去管理员。
  bool IsProtected(const Actor& actor, Id user_id) const;
  // 修改账号的角色和启停状态。
  // 前置条件：actor 为管理员；目标账号存在，且不受 IsProtected 保护。
  // 结果：两项同时生效；*changed 表示是否有实际变化，
  //       有变化时调用者应让该账号重新登录。
  Status UpdateAccess(const Actor& actor, Id user_id, Role role,
                      AccountStatus status, bool* changed);

  const User* FindUser(Id id) const;
  // 显示名；游客或找不到时返回 "游客"。
  std::string NameOf(Id id) const;
  // 指定角色的全部用户，按编号升序。
  std::vector<const User*> ListByRole(Role role) const;

  // 计算加盐密码哈希（FNV-1a 迭代，演示用）。
  static std::string HashPassword(const std::string& account,
                                  const std::string& password);

 private:
  Store* store_;
  AuditLog* audit_;
};

// 权限判断：actor 是否为该活动的组织者（管理员不算）。
bool IsOrganizerOf(const Actor& actor, const Activity& activity);
// 权限判断：actor 能否管理该活动（本人组织者或管理员）。
bool CanManage(const Actor& actor, const Activity& activity);
// 权限判断：actor 能否查看该活动。草稿和待审核只有组织者本人和管理员可见。
bool CanView(const Actor& actor, const Activity& activity);

}  // namespace ticketing

#endif  // SERVICE_ACCOUNT_SERVICE_H_
