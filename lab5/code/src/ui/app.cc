// Copyright 2026 R
#include "ui/app.h"

#include <algorithm>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

#include "common/file_util.h"
#include "common/time_util.h"
#include "ui/theme.h"

namespace ticketing {
namespace ui {
namespace {

constexpr char kDemoPassword[] = "12345678";

// 导航栏中的一个页面入口。
struct NavItem {
  const char* label;
  Screen screen;
};

bool NavButton(const char* label, bool active) {
  ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(1, 1, 1, 0));
  ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(1, 1, 1, 0.6f));
  ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(1, 1, 1, 0.9f));
  ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0, 0, 0, 0));
  if (active) {
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(
                                             ToneColor(Tone::kBlue)));
  } else {
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.2f, 0.27f, 0.38f, 1));
  }
  const bool clicked = ImGui::Button(label);
  if (active) {
    const ImVec2 min = ImGui::GetItemRectMin();
    const ImVec2 max = ImGui::GetItemRectMax();
    ImGui::GetWindowDrawList()->AddRectFilled(
        ImVec2(min.x + Px(12), max.y - Px(3)), ImVec2(max.x - Px(12), max.y),
        ToneColor(Tone::kBlue), Px(2));
  }
  ImGui::PopStyleColor(5);
  return clicked;
}

// 导航栏左侧的云朵标志。
void Logo() {
  const ImVec2 pos = ImGui::GetCursorScreenPos();
  const float size = Px(34);
  ImDrawList* list = ImGui::GetWindowDrawList();
  list->AddRectFilledMultiColor(pos, ImVec2(pos.x + size, pos.y + size),
                                IM_COL32(84, 190, 255, 255),
                                IM_COL32(84, 190, 255, 255),
                                IM_COL32(16, 132, 236, 255),
                                IM_COL32(16, 132, 236, 255));
  list->AddRect(pos, ImVec2(pos.x + size, pos.y + size),
                IM_COL32(255, 255, 255, 200), Px(10), 0, Px(2));
  const ImU32 white = IM_COL32(255, 255, 255, 255);
  list->AddCircleFilled(ImVec2(pos.x + size * 0.38f, pos.y + size * 0.55f),
                        size * 0.17f, white);
  list->AddCircleFilled(ImVec2(pos.x + size * 0.55f, pos.y + size * 0.45f),
                        size * 0.2f, white);
  list->AddCircleFilled(ImVec2(pos.x + size * 0.7f, pos.y + size * 0.58f),
                        size * 0.14f, white);
  list->AddRectFilled(ImVec2(pos.x + size * 0.28f, pos.y + size * 0.55f),
                      ImVec2(pos.x + size * 0.78f, pos.y + size * 0.72f),
                      white, size * 0.08f);
  ImGui::Dummy(ImVec2(size, size));
}

}  // namespace

App::App(System* system, net::Connection* connection, bool live_clock)
    : sys_(system), net_(connection), live_clock_(live_clock) {
  snprintf(account_, sizeof(account_), "%s", "alice");
  snprintf(password_, sizeof(password_), "%s", kDemoPassword);
  if (net_ != nullptr) {
    snprintf(server_, sizeof(server_), "%s", net_->address().c_str());
  }
}

void App::Run(Op op, Done done) {
  pending_ops_.emplace_back(std::move(op), std::move(done));
}

void App::RunPending() {
  // done 里可能再登记新的操作，这些操作留到下一帧执行。
  std::vector<std::pair<Op, Done>> ops;
  ops.swap(pending_ops_);
  for (const auto& [op, done] : ops) {
    if (live_clock_) sys_->clock.Set(ChinaNow());
    const Status status =
        net_ == nullptr ? op() : net_->Commit(&sys_->store, op);
    if (done) {
      done(status);
    } else {
      ShowResult(status);
    }
  }
}

void App::SyncBegin() {
  if (live_clock_) sys_->clock.Set(ChinaNow());
  if (net_ != nullptr) {
    // 只在帧开始时替换数据，这时界面还没有取任何指针。
    if (net_->ApplyUpdates(&sys_->store) && actor_.user_id != 0 &&
        sys_->store.FindUser(actor_.user_id) == nullptr) {
      Logout();
      ShowResult(Status::Error("账号已不存在，请重新登录"));
    }
    return;
  }
  // 单机运行时没有服务器代为处理截止、缺席等事件，自己每 10 秒处理一次。
  if (live_clock_ && ImGui::GetTime() >= next_schedule_) {
    next_schedule_ = ImGui::GetTime() + 10.0;
    sys_->scheduler.RunDue();
  }
}

void App::Go(Screen screen) {
  screen_ = screen;
  if (screen == Screen::kCheckin) checkin_history_.clear();
}

void App::OpenDetail(Id activity_id) {
  detail_id_ = activity_id;
  chosen_session_ = 0;
  chosen_type_ = 0;
  reply_to_ = 0;
  Go(Screen::kDetail);
}

void App::ShowResult(const Status& status) {
  toast_ = status.message();
  toast_ok_ = status.ok();
  toast_until_ = ImGui::GetTime() + 3.5;
}

void App::Logout() {
  actor_ = Actor();
  login_error_.clear();
  Go(Screen::kLogin);
}

bool App::DebugOpen(const std::string& account, Screen screen,
                    Id activity_id) {
  if (!account.empty()) {
    if (!sys_->accounts.Login(account, kDemoPassword, &actor_).ok()) {
      return false;
    }
  }
  Go(screen);
  if (screen == Screen::kDetail) OpenDetail(activity_id);
  if (screen == Screen::kEdit) LoadEditForm(activity_id);
  if (screen == Screen::kManage) manage_id_ = activity_id;
  return true;
}

std::string App::SessionText(const EventSession& session) const {
  return FormatShort(session.start_at).substr(0, 5) + " " +
         WeekdayName(session.start_at) + " " +
         FormatShort(session.start_at).substr(6) + "–" +
         FormatShort(session.end_at).substr(6) + " · " + session.location;
}

int App::Remaining(Id activity_id) const {
  int total = 0;
  for (const EventSession* session : sys_->store.SessionsOf(activity_id)) {
    if (session->cancelled || session->finished) continue;
    for (const TicketType* type : sys_->store.TicketTypesOf(session->id)) {
      if (!type->cancelled) total += sys_->registrations.Remaining(type->id);
    }
  }
  return total;
}

int App::Capacity(Id activity_id) const {
  // 和 Remaining 口径一致：还有未结束的场次时，只统计这些场次；
  // 全部结束后才统计全部场次，用于展示已结束活动的规模。
  const bool any_live = NextSession(activity_id) != nullptr;
  int total = 0;
  for (const EventSession* session : sys_->store.SessionsOf(activity_id)) {
    if (session->cancelled || (any_live && session->finished)) continue;
    for (const TicketType* type : sys_->store.TicketTypesOf(session->id)) {
      if (!type->cancelled) total += type->capacity;
    }
  }
  return total;
}

const EventSession* App::NextSession(Id activity_id) const {
  const EventSession* next = nullptr;
  for (const EventSession* session : sys_->store.SessionsOf(activity_id)) {
    if (session->cancelled || session->finished) continue;
    if (next == nullptr || session->start_at < next->start_at) next = session;
  }
  return next;
}

void App::FavoriteStar(Id activity_id) {
  if (!IsParticipant()) return;
  const bool on = sys_->favorites.IsFavorite(actor_, activity_id);
  ImGui::PushID(static_cast<int>(activity_id));
  ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(1, 1, 1, 0));
  ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(1, 1, 1, 0));
  ImGui::PushStyleColor(ImGuiCol_Text, on ? ImVec4(0.95f, 0.66f, 0.05f, 1)
                                          : ImVec4(0.7f, 0.76f, 0.85f, 1));
  if (ImGui::Button(on ? "★" : "☆")) {
    Run([this, on, activity_id] {
      return on ? sys_->favorites.Remove(actor_, activity_id)
                : sys_->favorites.Add(actor_, activity_id);
    });
  }
  ImGui::PopStyleColor(3);
  ImGui::PopID();
}

void App::DrawNav(float width) {
  BeginCard("nav", ImVec2(width, Px(64)), 0.82f,
            ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
  ImGui::SetCursorPosY(Px(15));
  Logo();
  ImGui::SameLine(0, Px(10));
  ImGui::SetCursorPosY(Px(16));
  Heading("活动现场", 20);
  ImGui::SameLine(0, Px(28));

  // 每种角色可以进入的页面。
  std::vector<NavItem> items;
  auto add = [&items](const char* label, Screen screen) {
    items.push_back({label, screen});
  };
  switch (actor_.role) {
    case Role::kGuest:
      add("活动广场", Screen::kPlaza);
      break;
    case Role::kParticipant:
      add("活动广场", Screen::kPlaza);
      add("我的票券", Screen::kTickets);
      add("消息与收藏", Screen::kMessages);
      break;
    case Role::kOrganizer:
      add("活动广场", Screen::kPlaza);
      add("我的活动", Screen::kMyActivities);
      add("名单统计", Screen::kManage);
      break;
    case Role::kChecker:
      add("检票", Screen::kCheckin);
      add("活动广场", Screen::kPlaza);
      break;
    case Role::kAdmin:
      add("审核台", Screen::kReview);
      add("平台统计与日志", Screen::kPlatform);
      add("活动广场", Screen::kPlaza);
      break;
  }
  for (const NavItem& item : items) {
    ImGui::SetCursorPosY(Px(13));
    bool active = screen_ == item.screen;
    if (item.screen == Screen::kPlaza && screen_ == Screen::kDetail) {
      active = true;
    }
    if (item.screen == Screen::kMyActivities && screen_ == Screen::kEdit) {
      active = true;
    }
    std::string label = item.label;
    if (item.screen == Screen::kMessages) {
      const int unread = sys_->notifier.UnreadCount(actor_);
      if (unread > 0) label += " (" + std::to_string(unread) + ")";
    }
    if (item.screen == Screen::kReview) {
      const size_t pending = sys_->reviews.PendingActivities(actor_).size() +
                             sys_->reviews.PendingChanges(actor_).size();
      if (pending > 0) label += " (" + std::to_string(pending) + ")";
    }
    if (NavButton(label.c_str(), active)) Go(item.screen);
    ImGui::SameLine(0, Px(4));
  }

  // 右侧：北京时间、在线状态和当前用户，宽度按内容计算后靠右放置。
  const Time clock = sys_->clock.Now();
  const std::string now = "北京时间 " + FormatTime(clock).substr(5, 5) + " " +
                          WeekdayName(clock) + " " +
                          FormatTime(clock).substr(11);
  const bool online = net_ != nullptr && net_->connected();
  const char* state = net_ == nullptr ? "" : online ? "● 在线" : "● 离线";
  const std::string who =
      actor_.user_id == 0
          ? std::string("游客")
          : sys_->accounts.NameOf(actor_.user_id) + " · " +
                RoleName(actor_.role);
  const char* exit_label = actor_.user_id == 0 ? "登录" : "退出";
  const float button_width = ImGui::CalcTextSize(exit_label).x +
                             ImGui::GetStyle().FramePadding.x * 2;
  const float right_width =
      ImGui::CalcTextSize(now.c_str()).x + Px(14) +
      (net_ == nullptr ? 0.0f : ImGui::CalcTextSize(state).x + Px(16)) +
      ImGui::CalcTextSize(who.c_str()).x + Px(10) + button_width + Px(20);
  ImGui::SetCursorPos(ImVec2(width - right_width, Px(19)));
  ImGui::PushStyleColor(ImGuiCol_Text, ToneColor(Tone::kBlue));
  ImGui::TextUnformatted(now.c_str());
  ImGui::PopStyleColor();
  if (net_ != nullptr) {
    ImGui::SameLine(0, Px(14));
    ImGui::PushStyleColor(ImGuiCol_Text,
                          ToneColor(online ? Tone::kGreen : Tone::kRed));
    ImGui::TextUnformatted(state);
    ImGui::PopStyleColor();
    if (ImGui::IsItemHovered()) {
      const std::string tip =
          online ? "已连接服务器 " + net_->address()
                 : "无法连接服务器 " + net_->address() + "：" +
                       net_->last_error() +
                       "。正在自动重试，修改暂时无法保存。";
      ImGui::SetTooltip("%s", tip.c_str());
    }
  }
  ImGui::SameLine(0, Px(16));
  ImGui::TextUnformatted(who.c_str());
  ImGui::SameLine(0, Px(10));
  ImGui::SetCursorPosY(Px(13));
  if (GhostButton(exit_label)) Logout();
  EndCard();
}

void App::DrawToast(ImVec2 size) {
  if (toast_.empty() || ImGui::GetTime() > toast_until_) return;
  ImDrawList* list = ImGui::GetForegroundDrawList();
  const ImVec2 text = ImGui::CalcTextSize(toast_.c_str());
  const ImVec2 pad(Px(20), Px(12));
  const ImVec2 min((size.x - text.x) * 0.5f - pad.x,
                   size.y - Px(80) - pad.y);
  const ImVec2 max(min.x + text.x + pad.x * 2, min.y + text.y + pad.y * 2);
  list->AddRectFilled(min, max,
                      toast_ok_ ? IM_COL32(22, 163, 106, 235)
                                : IM_COL32(225, 72, 80, 235),
                      Px(14));
  list->AddText(ImVec2(min.x + pad.x, min.y + pad.y), IM_COL32_WHITE,
                toast_.c_str());
}

void App::Frame(ImVec2 size) {
  SyncBegin();
  DrawSky(ImGui::GetBackgroundDrawList(), ImVec2(0, 0), size);
  ImGui::SetNextWindowPos(ImVec2(0, 0));
  ImGui::SetNextWindowSize(size);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(Px(24), Px(16)));
  ImGui::Begin("main", nullptr,
               ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground |
                   ImGuiWindowFlags_NoSavedSettings |
                   ImGuiWindowFlags_NoBringToFrontOnFocus |
                   ImGuiWindowFlags_NoScrollbar |
                   ImGuiWindowFlags_NoScrollWithMouse);
  ImGui::PopStyleVar();
  const float width = size.x - Px(48);
  if (screen_ != Screen::kLogin) {
    DrawNav(width);
    ImGui::Dummy(ImVec2(0, Px(4)));
  }
  const ImVec2 body(width, size.y - ImGui::GetCursorPosY() - Px(16));
  switch (screen_) {
    case Screen::kLogin: DrawLogin(size); break;
    case Screen::kPlaza: DrawPlaza(body); break;
    case Screen::kDetail: DrawDetail(body); break;
    case Screen::kTickets: DrawTickets(body); break;
    case Screen::kMessages: DrawMessages(body); break;
    case Screen::kCheckin: DrawCheckin(body); break;
    case Screen::kMyActivities: DrawMyActivities(body); break;
    case Screen::kEdit: DrawEdit(body); break;
    case Screen::kManage: DrawManage(body); break;
    case Screen::kReview: DrawReview(body); break;
    case Screen::kPlatform: DrawPlatform(body); break;
  }
  DrawCancelDialog();
  ImGui::End();
  RunPending();
  DrawToast(size);
  if (net_ == nullptr) {
    const Status saved = sys_->Persist();
    if (!saved.ok()) ShowResult(saved);
  } else if (sys_->store.dirty()) {
    // 正常情况下所有修改都经过 Run。万一有遗漏，也把它提交上去，
    // 否则下次同步时会被服务器数据覆盖。
    const Status status = net_->Commit(&sys_->store, [this] {
      sys_->store.MarkDirty();
      return Status::Ok();
    });
    if (!status.ok()) ShowResult(status);
  }
}

}  // namespace ui
}  // namespace ticketing
