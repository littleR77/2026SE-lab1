// Copyright 2026 R
// 集成测试（自底向上）：数据层 Store 与业务模块已有单元测试，
// 这里把它们与网络同步（net::Connection）和服务器（DataServer）组装起来，
// 通过真实的 TCP 连接验证多人在线使用时的完整流程。
// 涉及模块：M1 账户、M2 活动管理、M3 审核、M5/M6 报名与票券、M7 检票、
// M8 消息、S1 定时调度、S2 数据存储、网络同步、服务器，共 10 个。
#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <memory>
#include <string>
#include <thread>

#include "common/file_util.h"
#include "common/time_util.h"
#include "net/connection.h"
#include "server/data_server.h"
#include "service/system.h"

namespace ticketing {
namespace {

// 服务器在后台线程运行，可以停止和重新启动。
class ServerRunner {
 public:
  ServerRunner(const std::string& path, int port) : path_(path), port_(port) {}
  ~ServerRunner() { Stop(); }
  bool Start() {
    server_ = std::make_unique<server::DataServer>(path_);
    if (!server_->Open().ok()) return false;
    stop_ = false;
    thread_ = std::thread([this] { server_->Serve(port_, &stop_); });
    return true;
  }
  void Stop() {
    stop_ = true;
    if (thread_.joinable()) thread_.join();
    server_.reset();
  }
  std::string address() const { return "127.0.0.1:" + std::to_string(port_); }

 private:
  std::string path_;
  int port_;
  std::atomic<bool> stop_{false};
  std::unique_ptr<server::DataServer> server_;
  std::thread thread_;
};

// 一个客户端：本地数据副本加一条到服务器的连接。
struct Client {
  explicit Client(const std::string& address)
      : sys(ChinaNow()), link(address) {}
  // 服务器刚启动时可能还没开始监听，重试几次。
  bool Sync() {
    for (int i = 0; i < 50; ++i) {
      if (link.SyncNow(&sys.store).ok()) return true;
      std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    return false;
  }
  Actor Login(const std::string& account) {
    Actor actor;
    EXPECT_TRUE(sys.accounts.Login(account, "12345678", &actor).ok());
    return actor;
  }
  // 在最新数据上执行操作并提交到服务器。
  template <typename Op>
  Status Commit(Op op) {
    sys.clock.Set(ChinaNow());
    return link.Commit(&sys.store, op);
  }
  System sys;
  net::Connection link;
};

// 写一份初始数据：账号 + 一个从现在起可以报名、名额为 capacity 的活动。
struct Seeded {
  Id activity = 0, session = 0, type = 0;
};
Seeded WriteData(const std::string& path, int capacity, Time start_offset) {
  // 数据在 2 小时前准备好：审核时报名还没截止，活动能正常发布。
  System sys(ChinaNow() - 2 * kMinutesPerHour);
  Id id = 0;
  sys.accounts.Register("admin", "管理员", "12345678", Role::kAdmin, &id);
  const Actor admin{id, Role::kAdmin};
  sys.accounts.Register("org", "组织者", "12345678", Role::kOrganizer, &id);
  const Actor org{id, Role::kOrganizer};
  sys.accounts.Register("checker", "检票员", "12345678", Role::kChecker, &id);
  const Id checker = id;
  for (const char* name : {"alice", "bob", "carol"}) {
    sys.accounts.Register(name, name, "12345678", Role::kParticipant, &id);
  }
  const Time now = ChinaNow();
  ActivityDraft draft;
  draft.title = "集成测试音乐会";
  draft.category = "演出";
  SessionDraft s;
  s.location = "礼堂";
  s.reg_open_at = now - kMinutesPerDay;
  s.reg_close_at = now + start_offset - 60;
  s.checkin_start_at = now + start_offset - 30;
  s.start_at = now + start_offset;
  s.end_at = now + start_offset + 120;
  s.ticket_types.push_back({0, "普通票", capacity});
  draft.sessions.push_back(s);
  Seeded seeded;
  sys.activities.CreateDraft(org, draft, &seeded.activity);
  sys.activities.Submit(org, seeded.activity);
  sys.reviews.Approve(admin, seeded.activity,
                      sys.store.FindActivity(seeded.activity)->version);
  seeded.session = sys.store.SessionsOf(seeded.activity).front()->id;
  seeded.type = sys.store.TicketTypesOf(seeded.session).front()->id;
  sys.activities.AssignChecker(org, seeded.session, checker);
  sys.store.Save(path);
  return seeded;
}

class OnlineTest : public ::testing::Test {
 protected:
  void SetUp() override {
    static int next_port = 48100;
    port_ = next_port++;
    path_ = ExecutableDir() + "/integration_" + std::to_string(port_) + ".txt";
    RemoveFile(path_);
  }
  void TearDown() override { RemoveFile(path_); }

  int port_ = 0;
  std::string path_;
};

const Registration* RegOf(Store& store, Id user, Id session) {
  for (const Registration& r : store.data().registrations) {
    if (r.user_id == user && r.session_id == session) return &r;
  }
  return nullptr;
}

// 用例 1：组织者新建活动，另一台客户端上的管理员审核通过，参与者看到并报名。
TEST_F(OnlineTest, CreateReviewAndRegisterAcrossClients) {
  WriteData(path_, 10, 3 * kMinutesPerDay);
  ServerRunner server(path_, port_);
  ASSERT_TRUE(server.Start());
  Client org_client(server.address()), admin_client(server.address()),
      user_client(server.address());
  ASSERT_TRUE(org_client.Sync());
  const Actor org = org_client.Login("org");
  const Time now = ChinaNow();
  ActivityDraft draft;
  draft.title = "新讲座";
  draft.category = "讲座";
  SessionDraft s;
  s.location = "报告厅";
  s.reg_open_at = now - 60;
  s.reg_close_at = now + kMinutesPerDay;
  s.checkin_start_at = now + kMinutesPerDay + 30;
  s.start_at = now + kMinutesPerDay + 60;
  s.end_at = now + kMinutesPerDay + 120;
  s.ticket_types.push_back({0, "听众", 50});
  draft.sessions.push_back(s);
  Id lecture = 0;
  ASSERT_TRUE(org_client.Commit([&] {
    Status status = org_client.sys.activities.CreateDraft(org, draft, &lecture);
    if (status.ok()) status = org_client.sys.activities.Submit(org, lecture);
    return status;
  }).ok());

  ASSERT_TRUE(admin_client.Sync());
  const Actor admin = admin_client.Login("admin");
  ASSERT_EQ(admin_client.sys.reviews.PendingActivities(admin).size(), 1u);
  ASSERT_TRUE(admin_client.Commit([&] {
    return admin_client.sys.reviews.Approve(
        admin, lecture, admin_client.sys.store.FindActivity(lecture)->version);
  }).ok());

  ASSERT_TRUE(user_client.Sync());
  EXPECT_EQ(user_client.sys.store.FindActivity(lecture)->status,
            ActivityStatus::kPublished);
  const Actor alice = user_client.Login("alice");
  const Id session = user_client.sys.store.SessionsOf(lecture).front()->id;
  const Id type = user_client.sys.store.TicketTypesOf(session).front()->id;
  RegisterResult result;
  ASSERT_TRUE(user_client.Commit([&] {
    return user_client.sys.registrations.Register(alice, session, type,
                                                  &result);
  }).ok());
  EXPECT_FALSE(result.waitlisted);
  ASSERT_TRUE(org_client.Sync());
  EXPECT_EQ(org_client.sys.registrations.Remaining(type), 49);
}

// 用例 2：两个客户端基于同一版本数据抢最后一张票，只有一人成功。
TEST_F(OnlineTest, LastTicketRaceHasOneWinner) {
  const Seeded d = WriteData(path_, 1, 3 * kMinutesPerDay);
  ServerRunner server(path_, port_);
  ASSERT_TRUE(server.Start());
  Client a(server.address()), b(server.address());
  ASSERT_TRUE(a.Sync());
  ASSERT_TRUE(b.Sync());
  const Actor alice = a.Login("alice");
  const Actor bob = b.Login("bob");
  RegisterResult ra, rb;
  ASSERT_TRUE(a.Commit([&] {
    return a.sys.registrations.Register(alice, d.session, d.type, &ra);
  }).ok());
  // b 手里仍是旧版本：上传时冲突，取回最新数据后重做，进入候补。
  ASSERT_TRUE(b.Commit([&] {
    return b.sys.registrations.Register(bob, d.session, d.type, &rb);
  }).ok());
  EXPECT_FALSE(ra.waitlisted);
  EXPECT_TRUE(rb.waitlisted);
  Client check(server.address());
  ASSERT_TRUE(check.Sync());
  EXPECT_EQ(RegOf(check.sys.store, alice.user_id, d.session)->status,
            RegStatus::kConfirmed);
  EXPECT_EQ(RegOf(check.sys.store, bob.user_id, d.session)->status,
            RegStatus::kWaiting);
}

// 用例 3：退票后候补自动递补，被递补的人在自己的客户端收到消息。
TEST_F(OnlineTest, CancelPromotesWaitingAndNotifies) {
  const Seeded d = WriteData(path_, 1, 3 * kMinutesPerDay);
  ServerRunner server(path_, port_);
  ASSERT_TRUE(server.Start());
  Client a(server.address()), b(server.address());
  ASSERT_TRUE(a.Sync());
  const Actor alice = a.Login("alice");
  RegisterResult ra, rb;
  ASSERT_TRUE(a.Commit([&] {
    return a.sys.registrations.Register(alice, d.session, d.type, &ra);
  }).ok());
  ASSERT_TRUE(b.Sync());
  const Actor bob = b.Login("bob");
  ASSERT_TRUE(b.Commit([&] {
    return b.sys.registrations.Register(bob, d.session, d.type, &rb);
  }).ok());
  const int unread = b.sys.notifier.UnreadCount(bob);
  ASSERT_TRUE(a.Commit([&] {
    return a.sys.registrations.Cancel(alice, ra.registration_id);
  }).ok());
  ASSERT_TRUE(b.Sync());
  EXPECT_EQ(RegOf(b.sys.store, bob.user_id, d.session)->status,
            RegStatus::kConfirmed);
  EXPECT_GT(b.sys.notifier.UnreadCount(bob), unread);
}

// 用例 4：检票员在另一台客户端检票，持票人收到签到消息；重复检票被识别。
TEST_F(OnlineTest, CheckinFromCheckerClient) {
  // 场次 30 分钟后开始，检票已经开放。
  const Seeded d = WriteData(path_, 5, 30);
  ServerRunner server(path_, port_);
  ASSERT_TRUE(server.Start());
  Client user(server.address()), gate(server.address());
  ASSERT_TRUE(user.Sync());
  const Actor alice = user.Login("alice");
  RegisterResult r;
  // 报名已在 30 分钟前截止：把这台客户端的时钟拨到截止之前，模拟提前报名。
  const Status registered = user.link.Commit(&user.sys.store, [&] {
    user.sys.clock.Set(ChinaNow() - 90);
    return user.sys.registrations.Register(alice, d.session, d.type, &r);
  });
  ASSERT_TRUE(registered.ok()) << registered.message();
  const std::string code = user.sys.store.FindTicketOf(r.registration_id)->code;

  ASSERT_TRUE(gate.Sync());
  const Actor checker = gate.Login("checker");
  CheckinResult first, second;
  ASSERT_TRUE(gate.Commit([&] {
    first = gate.sys.checkins.Verify(checker, d.session, code);
    return Status::Ok();
  }).ok());
  ASSERT_TRUE(gate.Commit([&] {
    second = gate.sys.checkins.Verify(checker, d.session, code);
    return Status::Ok();
  }).ok());
  EXPECT_EQ(first.outcome, CheckinOutcome::kPassed);
  EXPECT_EQ(second.outcome, CheckinOutcome::kRepeated);
  ASSERT_TRUE(user.Sync());
  bool told = false;
  for (const Message* m : user.sys.notifier.ListMine(alice)) {
    if (m->content.find("签到") != std::string::npos) told = true;
  }
  EXPECT_TRUE(told);
}

// 用例 5：服务器启动时按北京时间处理已经结束的场次：缺席并结束活动。
TEST_F(OnlineTest, ServerSchedulerEndsPastActivity) {
  // 先在“过去”准备数据：活动 3 天前举行，alice 报名后没有到场。
  System past(ChinaNow() - 5 * kMinutesPerDay);
  Id id = 0;
  past.accounts.Register("admin", "管理员", "12345678", Role::kAdmin, &id);
  const Actor admin{id, Role::kAdmin};
  past.accounts.Register("org", "组织者", "12345678", Role::kOrganizer, &id);
  const Actor org{id, Role::kOrganizer};
  past.accounts.Register("alice", "alice", "12345678", Role::kParticipant, &id);
  const Actor alice{id, Role::kParticipant};
  const Time base = past.clock.Now();
  ActivityDraft draft;
  draft.title = "已经举行的活动";
  draft.category = "演出";
  SessionDraft s;
  s.location = "礼堂";
  s.reg_open_at = base - 60;
  s.reg_close_at = base + kMinutesPerDay;
  s.checkin_start_at = base + 2 * kMinutesPerDay - 30;
  s.start_at = base + 2 * kMinutesPerDay;
  s.end_at = base + 2 * kMinutesPerDay + 120;
  s.ticket_types.push_back({0, "普通票", 10});
  draft.sessions.push_back(s);
  Id activity = 0;
  past.activities.CreateDraft(org, draft, &activity);
  past.activities.Submit(org, activity);
  past.reviews.Approve(admin, activity,
                       past.store.FindActivity(activity)->version);
  const Id session = past.store.SessionsOf(activity).front()->id;
  const Id type = past.store.TicketTypesOf(session).front()->id;
  RegisterResult r;
  ASSERT_TRUE(past.registrations.Register(alice, session, type, &r).ok());
  ASSERT_TRUE(past.store.Save(path_).ok());

  ServerRunner server(path_, port_);
  ASSERT_TRUE(server.Start());
  Client client(server.address());
  ASSERT_TRUE(client.Sync());
  EXPECT_EQ(client.sys.store.FindActivity(activity)->status,
            ActivityStatus::kEnded);
  EXPECT_EQ(RegOf(client.sys.store, alice.user_id, session)->status,
            RegStatus::kAbsent);
}

// 用例 6：服务器停止时提交失败并撤销本地修改；重启后自动恢复。
TEST_F(OnlineTest, DisconnectRollsBackAndRecovers) {
  const Seeded d = WriteData(path_, 5, 3 * kMinutesPerDay);
  auto server = std::make_unique<ServerRunner>(path_, port_);
  ASSERT_TRUE(server->Start());
  Client a(server->address());
  ASSERT_TRUE(a.Sync());
  const Actor alice = a.Login("alice");
  server->Stop();
  const size_t before = a.sys.store.data().favorites.size();
  const Status failed = a.Commit([&] {
    return a.sys.favorites.Add(alice, d.activity);
  });
  EXPECT_FALSE(failed.ok());
  EXPECT_FALSE(a.link.connected());
  EXPECT_EQ(a.sys.store.data().favorites.size(), before);
  EXPECT_FALSE(a.sys.store.dirty());

  server = std::make_unique<ServerRunner>(path_, port_);
  ASSERT_TRUE(server->Start());
  ASSERT_TRUE(a.Sync());
  EXPECT_TRUE(a.Commit([&] {
    return a.sys.favorites.Add(alice, d.activity);
  }).ok());
  EXPECT_EQ(a.sys.store.data().favorites.size(), before + 1);
}

// 用例 7：服务器拒绝无法解析的上传数据，原数据不变。
TEST_F(OnlineTest, ServerRejectsMalformedUpload) {
  WriteData(path_, 5, 3 * kMinutesPerDay);
  server::DataServer server(path_);
  ASSERT_TRUE(server.Open().ok());
  const int64_t version = server.version();
  const net::Packet reply =
      server.Handle(net::Packet{"PUT", version, "not a data file"}, "test");
  EXPECT_EQ(reply.command, "ERROR");
  EXPECT_EQ(server.version(), version);
  const net::Packet get = server.Handle(net::Packet{"GET", 0, ""}, "test");
  EXPECT_EQ(get.command, "DATA");
  EXPECT_NE(get.body.find("集成测试音乐会"), std::string::npos);
}

}  // namespace
}  // namespace ticketing
