// Copyright 2026 R
// 业务规则测试：按实验一需求的验收方法逐条检查核心模块。
// 不依赖测试框架，失败时打印文件行号，最后返回失败数。
#include <atomic>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <string>
#include <thread>
#include <vector>

#include "common/file_util.h"
#include "common/time_util.h"
#include "net/connection.h"
#include "net/protocol.h"
#include "server/data_server.h"
#include "service/system.h"

namespace ticketing {
namespace {

int g_failures = 0;
int g_checks = 0;

#define EXPECT(cond)                                                  \
  do {                                                               \
    ++g_checks;                                                      \
    if (!(cond)) {                                                   \
      ++g_failures;                                                  \
      std::printf("  FAILED %s:%d: %s\n", __FILE__, __LINE__, #cond); \
    }                                                                \
  } while (0)

// 每个用例使用一套全新的系统和几个账号。
struct Fixture {
  Fixture() : sys(MakeTime(2026, 11, 1, 10, 0)) {
    Id id = 0;
    sys.accounts.Register("admin", "管理员", "12345678", Role::kAdmin, &id);
    admin = {id, Role::kAdmin};
    sys.accounts.Register("org", "组织者", "12345678", Role::kOrganizer, &id);
    org = {id, Role::kOrganizer};
    sys.accounts.Register("org2", "其他组织者", "12345678", Role::kOrganizer,
                          &id);
    org2 = {id, Role::kOrganizer};
    sys.accounts.Register("checker", "检票员", "12345678", Role::kChecker, &id);
    checker = {id, Role::kChecker};
    for (const char* name : {"alice", "bob", "carol"}) {
      sys.accounts.Register(name, name, "12345678", Role::kParticipant, &id);
      people.push_back({id, Role::kParticipant});
    }
  }

  // 一个场次 11/05 19:00，报名 11/01 09:00～11/05 12:00，检票 18:30 开始。
  static ActivityDraft Draft(int capacity) {
    ActivityDraft draft;
    draft.title = "测试活动";
    draft.category = "演出";
    SessionDraft session;
    session.location = "礼堂";
    session.reg_open_at = MakeTime(2026, 11, 1, 9, 0);
    session.reg_close_at = MakeTime(2026, 11, 5, 12, 0);
    session.checkin_start_at = MakeTime(2026, 11, 5, 18, 30);
    session.start_at = MakeTime(2026, 11, 5, 19, 0);
    session.end_at = MakeTime(2026, 11, 5, 21, 0);
    session.ticket_types.push_back({0, "普通票", capacity});
    draft.sessions.push_back(session);
    return draft;
  }

  Id Publish(int capacity) {
    Id id = 0;
    sys.activities.CreateDraft(org, Draft(capacity), &id);
    sys.activities.Submit(org, id);
    sys.reviews.Approve(admin, id, sys.store.FindActivity(id)->version);
    activity = id;
    session = sys.store.SessionsOf(id).front()->id;
    type = sys.store.TicketTypesOf(session).front()->id;
    return id;
  }

  Registration* Reg(Id id) { return sys.store.FindRegistration(id); }
  std::string Code(Id reg_id) { return sys.store.FindTicketOf(reg_id)->code; }

  System sys;
  Actor admin, org, org2, checker;
  std::vector<Actor> people;
  Id activity = 0, session = 0, type = 0;
};

void TestTime() {
  Time t = 0;
  EXPECT(ParseTime("2026-11-05 19:00", &t));
  EXPECT(FormatTime(t) == "2026-11-05 19:00");
  EXPECT(FormatShort(t) == "11/05 19:00");
  EXPECT(std::string(WeekdayName(t)) == "周四");
  EXPECT(!ParseTime("2026-02-30 10:00", &t));
  EXPECT(!ParseTime("2026-11-05 24:00", &t));
  EXPECT(!ParseTime("11-05", &t));
  EXPECT(ParseTime("2026-11-05", &t) && FormatTime(t) == "2026-11-05 00:00");
}

void TestDraftValidation() {
  ActivityDraft draft = Fixture::Draft(10);
  EXPECT(ActivityService::Validate(draft).ok());
  draft.sessions[0].checkin_start_at = draft.sessions[0].start_at + 1;
  EXPECT(!ActivityService::Validate(draft).ok());  // 检票开始晚于活动开始
  draft = Fixture::Draft(0);
  EXPECT(!ActivityService::Validate(draft).ok());  // 名额非正整数
  draft = Fixture::Draft(10);
  draft.sessions[0].ticket_types.push_back({0, "普通票", 5});
  EXPECT(!ActivityService::Validate(draft).ok());  // 同场次票种重名
}

void TestReviewFlow() {
  Fixture f;
  Id id = 0;
  EXPECT(f.sys.activities.CreateDraft(f.org, Fixture::Draft(5), &id).ok());
  EXPECT(!f.sys.activities.CreateDraft(f.people[0], Fixture::Draft(5), &id)
             .ok());
  std::vector<const Activity*> found;
  f.sys.queries.Search(Actor(), ActivityFilter(), &found);
  EXPECT(found.empty());  // 游客看不到草稿
  EXPECT(f.sys.activities.Submit(f.org, id).ok());
  EXPECT(!f.sys.activities.Submit(f.org, id).ok());  // 不能重复提交
  EXPECT(!f.sys.reviews.Reject(f.admin, id, "  ").ok());  // 驳回须有原因
  EXPECT(f.sys.reviews.Reject(f.admin, id, "时间冲突").ok());
  EXPECT(f.sys.store.FindActivity(id)->status == ActivityStatus::kDraft);
  EXPECT(f.sys.activities.Submit(f.org, id).ok());
  EXPECT(!f.sys.reviews.Approve(f.org, id, 1).ok());  // 组织者不能审核
  EXPECT(f.sys.reviews.Approve(f.admin, id, 1).ok());
  EXPECT(!f.sys.reviews.Approve(f.admin, id, 1).ok());  // 不能重复审核
  f.sys.queries.Search(Actor(), ActivityFilter(), &found);
  EXPECT(found.size() == 1);
}

void TestRegisterAndWaitlist() {
  Fixture f;
  f.Publish(1);
  RegisterResult r1, r2, again;
  EXPECT(f.sys.registrations.Register(f.people[0], f.session, f.type, &r1)
             .ok());
  EXPECT(!r1.waitlisted);
  EXPECT(f.sys.registrations.Register(f.people[1], f.session, f.type, &r2)
             .ok());
  EXPECT(r2.waitlisted && r2.position == 1);
  // 重复提交返回已有报名，不新增记录和票券。
  const size_t tickets = f.sys.store.data().tickets.size();
  EXPECT(f.sys.registrations.Register(f.people[0], f.session, f.type, &again)
            .ok());
  EXPECT(again.existing && again.registration_id == r1.registration_id);
  EXPECT(f.sys.store.data().tickets.size() == tickets);
  // 入队成功后本人收到一次提醒，其他人没有。
  EXPECT(f.sys.notifier.ListMine(f.people[1]).size() == 1);
  EXPECT(f.sys.notifier.ListMine(f.people[0]).empty());
  EXPECT(f.sys.registrations.Occupied(f.type) == 1);
  // 报名截止后拒绝新报名。
  f.sys.AdvanceClock(5 * kMinutesPerDay);
  RegisterResult late;
  EXPECT(!f.sys.registrations.Register(f.people[2], f.session, f.type, &late)
             .ok());
}

void TestCancelPromotesWaiting() {
  Fixture f;
  f.Publish(1);
  RegisterResult r1, r2, r3;
  f.sys.registrations.Register(f.people[0], f.session, f.type, &r1);
  f.sys.registrations.Register(f.people[1], f.session, f.type, &r2);
  f.sys.registrations.Register(f.people[2], f.session, f.type, &r3);
  const std::string voucher = f.Code(r2.registration_id);
  EXPECT(!f.sys.registrations.Cancel(f.people[1], r1.registration_id).ok());
  EXPECT(f.sys.registrations.Cancel(f.people[0], r1.registration_id).ok());
  EXPECT(f.Reg(r1.registration_id)->status == RegStatus::kCancelled);
  EXPECT(!f.sys.store.FindTicketOf(r1.registration_id)->valid);
  // 最早的候补递补，并换发正式票；候补凭证失效。
  EXPECT(f.Reg(r2.registration_id)->status == RegStatus::kConfirmed);
  EXPECT(!f.sys.store.FindTicketByCode(voucher)->valid);
  EXPECT(f.sys.store.FindTicketOf(r2.registration_id)->kind ==
        TicketKind::kFormal);
  EXPECT(f.sys.registrations.WaitingPosition(r3.registration_id) == 1);
  // 重复取消不重复释放名额。
  EXPECT(f.sys.registrations.Cancel(f.people[0], r1.registration_id).ok());
  EXPECT(f.Reg(r3.registration_id)->status == RegStatus::kWaiting);
  // 检票开始后不能退票。
  f.sys.clock.Set(MakeTime(2026, 11, 5, 18, 30));
  EXPECT(!f.sys.registrations.Cancel(f.people[1], r2.registration_id).ok());
}

void TestCheckin() {
  Fixture f;
  f.Publish(1);
  RegisterResult r1, r2;
  f.sys.registrations.Register(f.people[0], f.session, f.type, &r1);
  f.sys.registrations.Register(f.people[1], f.session, f.type, &r2);
  const std::string code = f.Code(r1.registration_id);
  f.sys.clock.Set(MakeTime(2026, 11, 5, 18, 40));
  EXPECT(f.sys.checkins.Verify(f.checker, f.session, code).outcome ==
        CheckinOutcome::kRejected);  // 未授权
  EXPECT(f.sys.activities.AssignChecker(f.org, f.session, f.checker.user_id)
            .ok());
  EXPECT(f.sys.checkins.Verify(f.checker, f.session, "TK-0000-0000").outcome ==
        CheckinOutcome::kRejected);
  EXPECT(f.sys.checkins
            .Verify(f.checker, f.session, f.Code(r2.registration_id))
            .outcome == CheckinOutcome::kRejected);  // 候补凭证
  EXPECT(f.sys.checkins.Verify(f.checker, f.session, code).outcome ==
        CheckinOutcome::kPassed);
  const CheckinResult repeat = f.sys.checkins.Verify(f.checker, f.session,
                                                     code);
  EXPECT(repeat.outcome == CheckinOutcome::kRepeated);
  EXPECT(repeat.checked_at == MakeTime(2026, 11, 5, 18, 40));
  EXPECT(f.sys.store.data().checkins.size() == 1);
  EXPECT(f.sys.checkins.CheckedInCount(f.session) == 1);
  // 签到成功给持票人发一条消息，重复核验不再发。
  int checkin_messages = 0;
  for (const Message* m : f.sys.notifier.ListMine(f.people[0])) {
    if (m->type == "签到成功") ++checkin_messages;
  }
  EXPECT(checkin_messages == 1);
  // 场次结束后不再出现在检票员的场次列表中。
  EXPECT(f.sys.checkins.AssignedSessions(f.checker).size() == 1);
  f.sys.clock.Set(MakeTime(2026, 11, 5, 21, 0));
  EXPECT(f.sys.checkins.AssignedSessions(f.checker).empty());
}

// 场次结束后，待审核的修改申请再也无法通过：管理员可以关闭，
// 定时调度也会自动标为已失效。
void TestStaleChangeRequest() {
  Fixture f;
  f.Publish(1);
  const EventSession* s = f.sys.store.FindSession(f.session);
  ChangeRequest change;
  change.activity_id = f.activity;
  change.session_id = f.session;
  change.new_location = "体育馆";
  change.new_start_at = s->start_at;
  change.new_end_at = s->end_at;
  change.new_reg_close_at = s->reg_close_at;
  change.new_checkin_start_at = s->checkin_start_at;
  change.capacities.push_back({f.type, 2});
  Id change_id = 0;
  EXPECT(f.sys.activities.RequestChange(f.org, change, &change_id).ok());
  // 还能审核时不允许关闭。
  EXPECT(f.sys.reviews.ChangeBlocker(
             *f.sys.store.FindChangeRequest(change_id)).empty());
  EXPECT(!f.sys.reviews.ExpireChange(f.admin, change_id).ok());

  f.sys.clock.Set(MakeTime(2026, 11, 5, 21, 30));
  int promoted = 0;
  EXPECT(!f.sys.reviews.ApproveChange(f.admin, change_id, &promoted).ok());
  EXPECT(!f.sys.reviews.ExpireChange(f.org, change_id).ok());  // 非管理员
  EXPECT(f.sys.reviews.ExpireChange(f.admin, change_id).ok());
  const ChangeRequest* closed = f.sys.store.FindChangeRequest(change_id);
  EXPECT(closed->status == ChangeStatus::kExpired);
  EXPECT(closed->reason == "该场次已结束");
  EXPECT(f.sys.reviews.PendingChanges(f.admin).empty());

  // 另一个活动的申请由定时调度自动失效。
  Fixture g;
  g.Publish(1);
  change.activity_id = g.activity;
  change.session_id = g.session;
  change.capacities[0].ticket_type_id = g.type;
  EXPECT(g.sys.activities.RequestChange(g.org, change, &change_id).ok());
  g.sys.clock.Set(MakeTime(2026, 11, 5, 21, 30));
  const SchedulerReport report = g.sys.scheduler.RunDue();
  EXPECT(report.changes_expired == 1);
  EXPECT(g.sys.store.FindChangeRequest(change_id)->status ==
         ChangeStatus::kExpired);
}

void TestSchedulerMarksAbsent() {
  Fixture f;
  f.Publish(2);
  RegisterResult r1, r2, r3;
  f.sys.registrations.Register(f.people[0], f.session, f.type, &r1);
  f.sys.registrations.Register(f.people[1], f.session, f.type, &r2);
  f.sys.registrations.Register(f.people[2], f.session, f.type, &r3);
  f.sys.activities.AssignChecker(f.org, f.session, f.checker.user_id);
  f.sys.clock.Set(MakeTime(2026, 11, 5, 18, 40));
  SchedulerReport report = f.sys.scheduler.RunDue();
  EXPECT(report.expired == 1);  // 报名截止后候补失效
  EXPECT(f.Reg(r3.registration_id)->status == RegStatus::kExpired);
  f.sys.checkins.Verify(f.checker, f.session, f.Code(r1.registration_id));
  f.sys.clock.Set(MakeTime(2026, 11, 5, 21, 0));
  report = f.sys.scheduler.RunDue();
  EXPECT(report.absent == 1 && report.ended == 1);
  EXPECT(f.Reg(r1.registration_id)->status == RegStatus::kCheckedIn);
  EXPECT(f.Reg(r2.registration_id)->status == RegStatus::kAbsent);
  EXPECT(!f.sys.store.FindTicketOf(r2.registration_id)->valid);
  EXPECT(f.sys.store.FindActivity(f.activity)->status ==
        ActivityStatus::kEnded);
  // 再次运行不会重复处理。
  report = f.sys.scheduler.RunDue();
  EXPECT(report.absent == 0 && report.ended == 0);
}

void TestCancelActivityClearsWaitlist() {
  Fixture f;
  f.Publish(1);
  RegisterResult r1, r2;
  f.sys.registrations.Register(f.people[0], f.session, f.type, &r1);
  f.sys.registrations.Register(f.people[1], f.session, f.type, &r2);
  CancelImpact impact;
  EXPECT(!f.sys.activities.CancelActivity(f.org2, f.activity, "原因", &impact)
             .ok());  // 不能取消他人活动
  EXPECT(!f.sys.activities.CancelActivity(f.org, f.activity, "", &impact).ok());
  EXPECT(f.sys.activities.CancelActivity(f.org, f.activity, "天气原因", &impact)
            .ok());
  EXPECT(impact.cancelled == 1 && impact.waitlist_removed == 1);
  // 报名转为已取消、票券失效；候补记录被删除，没有触发递补。
  EXPECT(f.Reg(r1.registration_id)->status == RegStatus::kCancelled);
  EXPECT(!f.sys.store.FindTicketOf(r1.registration_id)->valid);
  EXPECT(f.Reg(r2.registration_id) == nullptr);
  EXPECT(f.sys.store.FindTicketOf(r2.registration_id) == nullptr);
  // 报名的人收到的通知里写明了取消原因。
  bool told = false;
  for (const Message* m : f.sys.notifier.ListMine(f.people[0])) {
    if (m->content.find("原因：天气原因") != std::string::npos) told = true;
  }
  EXPECT(told);
  EXPECT(!f.sys.activities.CancelActivity(f.org, f.activity, "再次", &impact)
             .ok());
}

void TestChangeRequest() {
  Fixture f;
  f.Publish(1);
  RegisterResult r1, r2;
  f.sys.registrations.Register(f.people[0], f.session, f.type, &r1);
  f.sys.registrations.Register(f.people[1], f.session, f.type, &r2);
  const EventSession* s = f.sys.store.FindSession(f.session);
  ChangeRequest change;
  change.activity_id = f.activity;
  change.session_id = f.session;
  change.new_location = "体育馆";
  change.new_start_at = s->start_at;
  change.new_end_at = s->end_at;
  change.new_reg_close_at = s->reg_close_at;
  change.new_checkin_start_at = s->checkin_start_at;
  change.capacities.push_back({f.type, 0});
  Id change_id = 0;
  EXPECT(!f.sys.activities.RequestChange(f.org, change, &change_id).ok());
  change.capacities[0].capacity = 2;
  EXPECT(f.sys.activities.RequestChange(f.org, change, &change_id).ok());
  EXPECT(!f.sys.activities.RequestChange(f.org, change, nullptr).ok());
  // 审核前仍使用原配置。
  EXPECT(f.sys.store.FindSession(f.session)->location == "礼堂");
  EXPECT(f.sys.reviews.EstimatePromotion(
            *f.sys.store.FindChangeRequest(change_id)) == 1);
  int promoted = 0;
  EXPECT(f.sys.reviews.ApproveChange(f.admin, change_id, &promoted).ok());
  EXPECT(promoted == 1);
  EXPECT(f.sys.store.FindSession(f.session)->location == "体育馆");
  EXPECT(f.Reg(r2.registration_id)->status == RegStatus::kConfirmed);
  EXPECT(f.sys.store.FindActivity(f.activity)->version == 2);
  EXPECT(!f.sys.reviews.ApproveChange(f.admin, change_id, &promoted).ok());
}

void TestCommentsAndRatings() {
  Fixture f;
  f.Publish(5);
  Id guest_comment = 0, official = 0, mine = 0;
  EXPECT(!f.sys.comments.Post(Actor(), f.activity, 0, "", "你好", &mine).ok());
  EXPECT(f.sys.comments.Post(Actor(), f.activity, 0, "路人", "你好",
                            &guest_comment).ok());
  EXPECT(f.sys.store.FindComment(guest_comment)->badge == Badge::kGuest);
  EXPECT(f.sys.comments.Post(f.org, f.activity, guest_comment, "", "欢迎",
                            &official).ok());
  EXPECT(f.sys.store.FindComment(official)->badge == Badge::kOfficial);
  EXPECT(!f.sys.comments.Post(f.people[0], f.activity, 0, "", "   ", &mine)
             .ok());
  EXPECT(f.sys.comments.Post(f.people[0], f.activity, 0, "", "期待", &mine)
            .ok());
  EXPECT(!f.sys.comments.Like(f.people[0], mine).ok());  // 不能赞自己
  EXPECT(f.sys.comments.Like(f.people[1], mine).ok());
  EXPECT(f.sys.comments.Like(f.people[1], mine).ok());
  EXPECT(f.sys.comments.LikeCount(mine) == 1);  // 重复点赞只计一次
  EXPECT(f.sys.comments.Replies(guest_comment).size() == 1);
  // 活动结束前不能评分。
  EXPECT(!f.sys.comments.Rate(f.people[0], f.activity, 5).ok());
  f.sys.clock.Set(MakeTime(2026, 11, 5, 21, 0));
  f.sys.scheduler.RunDue();
  EXPECT(!f.sys.comments.Rate(f.people[0], f.activity, 6).ok());
  EXPECT(f.sys.comments.Rate(f.people[0], f.activity, 5).ok());
  EXPECT(f.sys.comments.Rate(f.people[1], f.activity, 4).ok());
  EXPECT(f.sys.comments.Rate(f.people[2], f.activity, 4).ok());
  EXPECT(f.sys.comments.Rate(f.people[2], f.activity, 4).ok());
  double average = 0;
  int count = 0;
  EXPECT(f.sys.comments.Average(f.activity, &average, &count));
  EXPECT(count == 3 && average > 4.33 && average < 4.34);
}

void TestFavoritesAndStats() {
  Fixture f;
  const Id first = f.Publish(2);
  const Id second = f.Publish(2);
  EXPECT(f.sys.favorites.Add(f.people[0], first).ok());
  f.sys.clock.Advance(1);
  EXPECT(f.sys.favorites.Add(f.people[0], second).ok());
  EXPECT(f.sys.favorites.Add(f.people[0], second).ok());
  std::vector<const Favorite*> list = f.sys.favorites.ListMine(f.people[0]);
  EXPECT(list.size() == 2 && list[0]->activity_id == second);
  EXPECT(f.sys.favorites.Remove(f.people[0], second).ok());
  EXPECT(f.sys.favorites.ListMine(f.people[0]).size() == 1);

  RegisterResult r;
  f.sys.registrations.Register(f.people[0], f.session, f.type, &r);
  f.sys.registrations.Register(f.people[1], f.session, f.type, &r);
  f.sys.registrations.Register(f.people[2], f.session, f.type, &r);
  Counts counts;
  EXPECT(f.sys.stats.ActivityCounts(f.org, second, &counts).ok());
  EXPECT(counts.capacity == 2 && counts.occupied() == 2 &&
        counts.waiting == 1);
  EXPECT(counts.checkin_rate() == 0.0);
  EXPECT(!f.sys.stats.ActivityCounts(f.org2, second, &counts).ok());
  EXPECT(!f.sys.stats.PlatformCounts(f.org, &counts).ok());
  std::vector<RosterRow> rows;
  EXPECT(f.sys.stats.Roster(f.admin, second, &rows).ok());
  EXPECT(rows.size() == 3);  // 名单包含候补
}

void TestPersistence() {
  Fixture f;
  f.Publish(1);
  RegisterResult r1, r2;
  f.sys.registrations.Register(f.people[0], f.session, f.type, &r1);
  f.sys.registrations.Register(f.people[1], f.session, f.type, &r2);
  const std::string path = ExecutableDir() + "/core_test_data.txt";
  EXPECT(f.sys.store.Save(path).ok());
  System reopened(0);
  EXPECT(reopened.store.Load(path).ok());
  const Data& a = f.sys.store.data();
  const Data& b = reopened.store.data();
  EXPECT(a.registrations.size() == b.registrations.size());
  EXPECT(a.tickets.size() == b.tickets.size());
  EXPECT(a.messages.size() == b.messages.size());
  EXPECT(a.logs.size() == b.logs.size());
  EXPECT(b.messages.front().content == a.messages.front().content);
  EXPECT(reopened.store.FindTicketOf(r1.registration_id)->code ==
        f.Code(r1.registration_id));
  Actor login;
  EXPECT(reopened.accounts.Login("alice", "12345678", &login).ok());
  EXPECT(!reopened.accounts.Login("alice", "wrong!", &login).ok());
  EXPECT(RemoveFile(path));
}

// 已读消息可以删除，未读和别人的不行；删除标记能保存，旧格式文件也能读。
void TestMessageDelete() {
  Fixture f;
  f.Publish(1);
  RegisterResult r1, r2;
  f.sys.registrations.Register(f.people[0], f.session, f.type, &r1);
  f.sys.registrations.Register(f.people[1], f.session, f.type, &r2);
  const Actor& bob = f.people[1];  // 进入候补，收到一条候补提醒
  std::vector<const Message*> mine = f.sys.notifier.ListMine(bob);
  EXPECT(mine.size() == 1);
  const Id id = mine.front()->id;
  EXPECT(!f.sys.notifier.Delete(bob, id).ok());           // 未读
  f.sys.notifier.MarkAllRead(bob);
  EXPECT(!f.sys.notifier.Delete(f.people[0], id).ok());   // 别人的
  EXPECT(f.sys.notifier.Delete(bob, id).ok());
  EXPECT(f.sys.notifier.ListMine(bob).empty());
  EXPECT(!f.sys.notifier.Delete(bob, id).ok());           // 已删除
  // 事件键仍在，同一事件不会再次通知。
  const std::string key = "waitlist:" + std::to_string(r2.registration_id);
  EXPECT(!f.sys.notifier.Notify(bob.user_id, r2.registration_id, "候补提醒",
                                "重复", key));

  const std::string path = ExecutableDir() + "/core_test_messages.txt";
  EXPECT(f.sys.store.Save(path).ok());
  System reopened(0);
  EXPECT(reopened.store.Load(path).ok());
  EXPECT(reopened.notifier.ListMine(bob).empty());
  // 去掉 MSG 行最后的删除标记，模拟旧版本保存的文件。
  std::string text;
  EXPECT(ReadWholeFile(path, &text));
  std::string old_format;
  size_t start = 0;
  while (start < text.size()) {
    size_t end = text.find('\n', start);
    if (end == std::string::npos) end = text.size();
    std::string line = text.substr(start, end - start);
    if (line.compare(0, 4, "MSG\t") == 0) line.erase(line.rfind('\t'));
    old_format += line + "\n";
    start = end + 1;
  }
  EXPECT(WriteWholeFile(path, old_format));
  System legacy(0);
  EXPECT(legacy.store.Load(path).ok());
  EXPECT(legacy.notifier.ListMine(bob).size() == 1);
  EXPECT(RemoveFile(path));
}

void TestSeedData() {
  System sys(MakeTime(2026, 11, 1, 10, 0));
  sys.Seed();
  // 演示数据应覆盖各种状态。
  int published = 0, ended = 0, cancelled = 0, pending = 0, draft = 0;
  for (const Activity& activity : sys.store.data().activities) {
    switch (activity.status) {
      case ActivityStatus::kPublished: ++published; break;
      case ActivityStatus::kEnded: ++ended; break;
      case ActivityStatus::kCancelled: ++cancelled; break;
      case ActivityStatus::kPending: ++pending; break;
      case ActivityStatus::kDraft: ++draft; break;
    }
  }
  EXPECT(published == 4 && ended == 1 && cancelled == 1 && pending == 1 &&
        draft == 1);
  EXPECT(sys.store.data().checkins.size() == 3);
  EXPECT(sys.store.data().change_requests.size() == 1);
  Actor alice;
  EXPECT(sys.accounts.Login("alice", "12345678", &alice).ok());
  EXPECT(sys.notifier.UnreadCount(alice) >= 1);
}

// 演示数据整体平移到启动当天，活动与“今天”的先后关系不变。
void TestSeedShift() {
  System sys(MakeTime(2026, 12, 15, 9, 0));  // 比 11/01 晚 44 天
  sys.Seed();
  const Activity* lawn = nullptr;
  for (const Activity& activity : sys.store.data().activities) {
    if (activity.title == "草坪音乐会 · 秋日限定") lawn = &activity;
  }
  EXPECT(lawn != nullptr);
  if (lawn == nullptr) return;
  EXPECT(lawn->status == ActivityStatus::kPublished);
  EXPECT(sys.store.SessionsOf(lawn->id).front()->start_at ==
         MakeTime(2026, 12, 19, 19, 0));
}

// 北京时间与 UTC 相差 8 小时。
void TestChinaNow() {
  const int64_t utc_minutes = static_cast<int64_t>(std::time(nullptr)) / 60;
  const Time diff = ChinaNow() - utc_minutes;
  EXPECT(diff >= 8 * 60 && diff <= 8 * 60 + 1);
}

// 一个从现在起可以报名、只有 1 个名额的活动，保存为服务器数据文件。
void WriteOnlineData(const std::string& path, Id* session, Id* type) {
  Fixture f;
  f.sys.clock.Set(ChinaNow());
  const Time now = ChinaNow();
  ActivityDraft draft = Fixture::Draft(1);
  SessionDraft& s = draft.sessions.front();
  s.reg_open_at = now - kMinutesPerDay;
  s.reg_close_at = now + kMinutesPerDay;
  s.checkin_start_at = now + 2 * kMinutesPerDay;
  s.start_at = now + 2 * kMinutesPerDay + 30;
  s.end_at = now + 2 * kMinutesPerDay + 150;
  Id id = 0;
  f.sys.activities.CreateDraft(f.org, draft, &id);
  f.sys.activities.Submit(f.org, id);
  f.sys.reviews.Approve(f.admin, id, f.sys.store.FindActivity(id)->version);
  *session = f.sys.store.SessionsOf(id).front()->id;
  *type = f.sys.store.TicketTypesOf(*session).front()->id;
  f.sys.store.Save(path);
}

// 服务器对取数据、上传、冲突和错误数据的应答。
void TestServerProtocol() {
  const std::string path = ExecutableDir() + "/core_test_server.txt";
  Id session = 0, type = 0;
  WriteOnlineData(path, &session, &type);
  server::DataServer server(path);
  EXPECT(server.Open().ok());
  const int64_t v1 = server.version();

  net::Packet reply = server.Handle(net::Packet{"GET", 0, ""}, "test");
  EXPECT(reply.command == "DATA" && reply.version == v1);
  const std::string data = reply.body;
  reply = server.Handle(net::Packet{"GET", v1, ""}, "test");
  EXPECT(reply.command == "SAME" && reply.body.empty());

  reply = server.Handle(net::Packet{"PUT", v1, "乱码"}, "test");
  EXPECT(reply.command == "ERROR" && server.version() == v1);
  reply = server.Handle(net::Packet{"PUT", v1 - 1, data}, "test");
  EXPECT(reply.command == "CONFLICT" && reply.body == data);

  System client(ChinaNow());
  EXPECT(client.store.Parse(data).ok());
  Actor alice;
  client.accounts.Login("alice", "12345678", &alice);
  RegisterResult r;
  EXPECT(client.registrations.Register(alice, session, type, &r).ok());
  reply = server.Handle(net::Packet{"PUT", v1, client.store.Serialize()},
                        "test");
  EXPECT(reply.command == "OK" && reply.version == v1 + 1);
  EXPECT(server.system().store.data().registrations.size() == 1);

  // 重新打开服务器，数据还在，版本号和之前不同，客户端会重新取数据。
  server::DataServer reopened(path);
  EXPECT(reopened.Open().ok());
  EXPECT(reopened.version() != v1 + 1);
  EXPECT(reopened.system().store.data().registrations.size() == 1);
  EXPECT(RemoveFile(path));
}

// 两个客户端通过真实的网络连接同时抢最后一张票：只有一人成功，另一人候补。
void TestOnlineRace() {
  const std::string path = ExecutableDir() + "/core_test_online.txt";
  Id session = 0, type = 0;
  WriteOnlineData(path, &session, &type);
  server::DataServer server(path);
  EXPECT(server.Open().ok());
  constexpr int kPort = 47878;
  std::atomic<bool> stop{false};
  std::thread serving([&] { server.Serve(kPort, &stop); });

  const std::string address = "127.0.0.1:" + std::to_string(kPort);
  net::Connection link_a(address), link_b(address);
  System a(ChinaNow()), b(ChinaNow());
  bool synced = false;
  for (int i = 0; i < 50 && !synced; ++i) {  // 等服务器开始监听
    synced = link_a.SyncNow(&a.store).ok();
    if (!synced) std::this_thread::sleep_for(std::chrono::milliseconds(100));
  }
  EXPECT(synced);
  EXPECT(link_b.SyncNow(&b.store).ok());

  Actor alice, bob;
  a.accounts.Login("alice", "12345678", &alice);
  b.accounts.Login("bob", "12345678", &bob);
  RegisterResult ra, rb;
  // A 先提交成功；B 手里还是旧数据，提交时冲突，在最新数据上重做后进入候补。
  EXPECT(link_a.Commit(&a.store, [&] {
    return a.registrations.Register(alice, session, type, &ra);
  }).ok());
  EXPECT(!ra.waitlisted);
  EXPECT(link_b.Commit(&b.store, [&] {
    return b.registrations.Register(bob, session, type, &rb);
  }).ok());
  EXPECT(rb.waitlisted);
  EXPECT(b.store.data().registrations.size() == 2);  // B 已看到 A 的报名

  // 只读操作不会上传，也不会改变版本。
  const int64_t before = server.version();
  EXPECT(link_a.Commit(&a.store, [] { return Status::Ok(); }).ok());
  EXPECT(server.version() == before);

  // 服务器上的最终数据：1 人报名成功，1 人候补，没有超卖。
  int confirmed = 0, waiting = 0;
  for (const Registration& reg : server.system().store.data().registrations) {
    if (reg.status == RegStatus::kConfirmed) ++confirmed;
    if (reg.status == RegStatus::kWaiting) ++waiting;
  }
  EXPECT(confirmed == 1 && waiting == 1);

  stop = true;
  serving.join();

  // 服务器停止后提交失败，本地修改被撤销。
  const size_t count = a.store.data().favorites.size();
  const Id activity = a.store.FindSession(session)->activity_id;
  EXPECT(!link_a.Commit(&a.store, [&] {
    return a.favorites.Add(alice, activity);
  }).ok());
  EXPECT(a.store.data().favorites.size() == count);
  EXPECT(!a.store.dirty());
  EXPECT(RemoveFile(path));
}

}  // namespace
}  // namespace ticketing

int main() {
  // 不缓冲输出，程序中途出错时也能看到已经完成的用例。
  std::setvbuf(stdout, nullptr, _IONBF, 0);
  using ticketing::g_checks;
  using ticketing::g_failures;
  struct Case {
    const char* name;
    void (*run)();
  };
  const Case cases[] = {
      {"时间解析与格式化", ticketing::TestTime},
      {"草稿校验", ticketing::TestDraftValidation},
      {"申办审核流程", ticketing::TestReviewFlow},
      {"报名、重复报名与候补", ticketing::TestRegisterAndWaitlist},
      {"退票与自动递补", ticketing::TestCancelPromotesWaiting},
      {"检票与重复检票", ticketing::TestCheckin},
      {"定时调度：候补失效与缺席", ticketing::TestSchedulerMarksAbsent},
      {"取消活动清空候补", ticketing::TestCancelActivityClearsWaitlist},
      {"修改申请与扩容递补", ticketing::TestChangeRequest},
      {"无法通过的修改申请失效", ticketing::TestStaleChangeRequest},
      {"评论、点赞与评分", ticketing::TestCommentsAndRatings},
      {"收藏与统计", ticketing::TestFavoritesAndStats},
      {"数据保存与读取", ticketing::TestPersistence},
      {"删除已读消息", ticketing::TestMessageDelete},
      {"演示数据", ticketing::TestSeedData},
      {"演示数据平移到当天", ticketing::TestSeedShift},
      {"北京时间", ticketing::TestChinaNow},
      {"服务器应答", ticketing::TestServerProtocol},
      {"两个客户端同时抢票", ticketing::TestOnlineRace},
  };
  for (const Case& c : cases) {
    const int before = g_failures;
    c.run();
    std::printf("[%s] %s\n", g_failures == before ? "通过" : "失败", c.name);
  }
  std::printf("共 %d 项检查，失败 %d 项\n", g_checks, g_failures);
  return g_failures == 0 ? 0 : 1;
}
