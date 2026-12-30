// Copyright 2026 R
// 实验四修复的缺陷对应的回归测试（GTest）。
// 每个测试都在修复前失败（或崩溃），修复后通过。
#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "service/system.h"

namespace ticketing {
namespace {

class RegressionTest : public ::testing::Test {
 protected:
  RegressionTest() : sys_(MakeTime(2026, 11, 1, 10, 0)) {
    Id id = 0;
    sys_.accounts.Register("admin", "管理员", "12345678", Role::kAdmin, &id);
    admin_ = {id, Role::kAdmin};
    sys_.accounts.Register("org", "组织者", "12345678", Role::kOrganizer, &id);
    org_ = {id, Role::kOrganizer};
    sys_.accounts.Register("alice", "alice", "12345678", Role::kParticipant,
                           &id);
    alice_ = {id, Role::kParticipant};
  }

  // 一个场次 11/05 19:00，报名 11/01 09:00～11/05 12:00，检票 18:30 开始。
  void Publish() {
    ActivityDraft draft;
    draft.title = "回归测试活动";
    draft.category = "讲座";
    SessionDraft session;
    session.location = "礼堂";
    session.reg_open_at = MakeTime(2026, 11, 1, 9, 0);
    session.reg_close_at = MakeTime(2026, 11, 5, 12, 0);
    session.checkin_start_at = MakeTime(2026, 11, 5, 18, 30);
    session.start_at = MakeTime(2026, 11, 5, 19, 0);
    session.end_at = MakeTime(2026, 11, 5, 21, 0);
    session.ticket_types.push_back({0, "普通票", 10});
    draft.sessions.push_back(session);
    ASSERT_TRUE(sys_.activities.CreateDraft(org_, draft, &activity_).ok());
    ASSERT_TRUE(sys_.activities.Submit(org_, activity_).ok());
    ASSERT_TRUE(sys_.reviews
                    .Approve(admin_, activity_,
                             sys_.store.FindActivity(activity_)->version)
                    .ok());
    session_ = sys_.store.SessionsOf(activity_).front()->id;
    type_ = sys_.store.TicketTypesOf(session_).front()->id;
  }

  System sys_;
  Actor admin_, org_, alice_;
  Id activity_ = 0, session_ = 0, type_ = 0;
};

// 缺陷 2（大模型分析发现）：修改申请可以把场次改到当前时间之前。
TEST_F(RegressionTest, ChangeRequestRejectsStartInThePast) {
  Publish();
  sys_.clock.Set(MakeTime(2026, 11, 3, 10, 0));
  ChangeRequest change;
  change.activity_id = activity_;
  change.session_id = session_;
  change.new_location = "礼堂";
  // 各时间之间的先后关系都正确，但开始时间已经过去。
  change.new_reg_close_at = MakeTime(2026, 11, 2, 12, 0);
  change.new_checkin_start_at = MakeTime(2026, 11, 2, 18, 30);
  change.new_start_at = MakeTime(2026, 11, 2, 19, 0);
  change.new_end_at = MakeTime(2026, 11, 2, 21, 0);
  const Status status = sys_.activities.RequestChange(org_, change, nullptr);
  EXPECT_FALSE(status.ok());

  // 改到将来仍然允许。
  change.new_reg_close_at = MakeTime(2026, 11, 6, 12, 0);
  change.new_checkin_start_at = MakeTime(2026, 11, 6, 18, 30);
  change.new_start_at = MakeTime(2026, 11, 6, 19, 0);
  change.new_end_at = MakeTime(2026, 11, 6, 21, 0);
  EXPECT_TRUE(sys_.activities.RequestChange(org_, change, nullptr).ok());
}

// 缺陷 3（模糊测试发现）：上传的数据中报名记录引用了不存在的场次，
// 服务器照单全收，之后取消活动时空指针崩溃。
// 修复一：Store::Parse 检查各记录之间的引用，拒绝这样的数据。
TEST_F(RegressionTest, ParseRejectsDanglingReferences) {
  Publish();
  RegisterResult result;
  ASSERT_TRUE(
      sys_.registrations.Register(alice_, session_, type_, &result).ok());
  const Id reg = result.registration_id;
  const std::string good = sys_.store.Serialize();
  Store parsed;
  ASSERT_TRUE(parsed.Parse(good).ok());

  // 把报名记录里的场次编号改成不存在的 99999。
  const std::string needle =
      "REG\t" + std::to_string(reg) + "\t" + std::to_string(alice_.user_id) +
      "\t" + std::to_string(session_) + "\t";
  const size_t at = good.find(needle);
  ASSERT_NE(at, std::string::npos);
  std::string bad = good;
  bad.replace(at, needle.size(),
              "REG\t" + std::to_string(reg) + "\t" +
                  std::to_string(alice_.user_id) + "\t99999\t");
  EXPECT_FALSE(parsed.Parse(bad).ok());

  // 场次指向不存在的活动。
  const std::string bad_session =
      good + "SES\t88888\t77777\t某地\t0\t10\t0\t5\t1\t0\t0\n";
  EXPECT_FALSE(parsed.Parse(bad_session).ok());

  // 枚举值越界（角色 99）。
  std::string bad_role = good + "USER\t66666\tx\tx\th\t99\n";
  EXPECT_FALSE(parsed.Parse(bad_role).ok());
}

// 修复二：即使内存中的数据已经不一致，取消活动也不能崩溃。
TEST_F(RegressionTest, CancelSkipsRegistrationWithMissingSession) {
  Publish();
  RegisterResult result;
  ASSERT_TRUE(
      sys_.registrations.Register(alice_, session_, type_, &result).ok());
  const Id reg = result.registration_id;
  sys_.store.FindRegistration(reg)->session_id = 99999;
  CancelImpact impact;
  EXPECT_TRUE(
      sys_.activities.CancelActivity(org_, activity_, "测试", &impact).ok());
}

}  // namespace
}  // namespace ticketing
