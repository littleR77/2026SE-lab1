// Copyright 2026 R
#include "ui/date_picker.h"

#include <algorithm>
#include <cstdio>
#include <string>

#include "common/time_util.h"
#include "imgui/imgui.h"
#include "ui/theme.h"

namespace ticketing {
namespace ui {
namespace {

struct DateParts {
  int year = 0;
  int month = 0;
  int day = 0;
  int hour = 0;
  int minute = 0;
};

// "2026-11-05 19:00" 各段的位置是固定的。
DateParts Split(Time time) {
  const std::string text = FormatTime(time);
  DateParts p;
  p.year = std::stoi(text.substr(0, 4));
  p.month = std::stoi(text.substr(5, 2));
  p.day = std::stoi(text.substr(8, 2));
  p.hour = std::stoi(text.substr(11, 2));
  p.minute = std::stoi(text.substr(14, 2));
  return p;
}

int DaysInMonth(int year, int month) {
  const Time first = MakeTime(year, month, 1, 0, 0);
  const Time next = month == 12 ? MakeTime(year + 1, 1, 1, 0, 0)
                                : MakeTime(year, month + 1, 1, 0, 0);
  return static_cast<int>((next - first) / kMinutesPerDay);
}

// 周一为 0、周日为 6。1970-01-01 是周四。
int WeekdayIndex(Time time) {
  int64_t days = time / kMinutesPerDay;
  if (time < 0 && time % kMinutesPerDay != 0) --days;
  return static_cast<int>(((days + 3) % 7 + 7) % 7);
}

void Write(char* buffer, size_t size, const DateParts& p, bool with_time) {
  if (with_time) {
    snprintf(buffer, size, "%04d-%02d-%02d %02d:%02d", p.year, p.month, p.day,
             p.hour, p.minute);
  } else {
    snprintf(buffer, size, "%04d-%02d-%02d", p.year, p.month, p.day);
  }
}

// 日历图标按钮：圆角方框、顶部色条、两个挂环和日期格点。
bool CalendarButton(float size) {
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const bool clicked = ImGui::InvisibleButton("calendar_button",
                                              ImVec2(size, size));
  const bool hovered = ImGui::IsItemHovered();
  if (hovered) ImGui::SetTooltip("在日历中选择");
  ImDrawList* list = ImGui::GetWindowDrawList();
  const ImU32 color = ToneColor(Tone::kBlue);
  const auto at = [&](float x, float y) {
    return ImVec2(p.x + size * x, p.y + size * y);
  };
  list->AddRectFilled(p, ImVec2(p.x + size, p.y + size),
                      hovered ? IM_COL32(255, 255, 255, 255)
                              : IM_COL32(255, 255, 255, 215),
                      size * 0.5f);
  const float t = std::max(1.0f, size * 0.06f);
  list->AddRect(at(0.24f, 0.28f), at(0.76f, 0.78f), color, size * 0.06f, 0, t);
  list->AddRectFilled(at(0.24f, 0.28f), at(0.76f, 0.4f), color, size * 0.06f,
                      ImDrawFlags_RoundCornersTop);
  list->AddLine(at(0.37f, 0.2f), at(0.37f, 0.33f), color, t);
  list->AddLine(at(0.63f, 0.2f), at(0.63f, 0.33f), color, t);
  for (int row = 0; row < 2; ++row) {
    for (int col = 0; col < 3; ++col) {
      list->AddCircleFilled(at(0.35f + col * 0.15f, 0.52f + row * 0.14f),
                            size * 0.035f, color);
    }
  }
  return clicked;
}

// 月历中的一天。selected 实心蓝底，today 蓝色描边。
bool DayCell(int day, bool selected, bool today, float size) {
  char label[8];
  snprintf(label, sizeof(label), "%d", day);
  const ImU32 blue = ToneColor(Tone::kBlue);
  ImGui::PushStyleColor(ImGuiCol_Button,
                        selected ? ImGui::ColorConvertU32ToFloat4(blue)
                                 : ImVec4(0, 0, 0, 0));
  ImGui::PushStyleColor(ImGuiCol_ButtonHovered,
                        selected ? ImGui::ColorConvertU32ToFloat4(blue)
                                 : ImVec4(0.85f, 0.92f, 1.0f, 1.0f));
  ImGui::PushStyleColor(ImGuiCol_ButtonActive,
                        ImVec4(0.75f, 0.86f, 1.0f, 1.0f));
  ImGui::PushStyleColor(ImGuiCol_Text,
                        selected ? ImVec4(1, 1, 1, 1)
                        : today  ? ImGui::ColorConvertU32ToFloat4(blue)
                                 : ImVec4(0.12f, 0.16f, 0.24f, 1.0f));
  ImGui::PushStyleColor(ImGuiCol_Border, ImGui::ColorConvertU32ToFloat4(blue));
  ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize,
                      today && !selected ? Px(1.5f) : 0.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, size * 0.5f);
  const bool clicked = ImGui::Button(label, ImVec2(size, size));
  ImGui::PopStyleVar(2);
  ImGui::PopStyleColor(5);
  return clicked;
}

}  // namespace

bool DateField(const char* id, const char* hint, char* buffer, size_t size,
               float width, Time today, bool with_time) {
  ImGui::PushID(id);
  const float icon = ImGui::GetFrameHeight();
  const float gap = Px(4);
  ImGui::SetNextItemWidth(std::max(Px(60), width - icon - gap));
  bool changed = ImGui::InputTextWithHint("##text", hint, buffer, size);
  ImGui::SameLine(0, gap);

  // 当前显示的月份保存在所在窗口的状态存储里，键随输入框不同。
  ImGuiStorage* storage = ImGui::GetStateStorage();
  const ImGuiID month_key = ImGui::GetID("shown_month");
  Time selected = 0;
  const bool has_selected = ParseTime(buffer, &selected);
  if (CalendarButton(icon)) {
    const DateParts base = Split(has_selected ? selected : today);
    storage->SetInt(month_key, base.year * 12 + base.month - 1);
    ImGui::OpenPopup("calendar");
  }
  // 弹窗贴在日历按钮下方、右边对齐，而不是出现在鼠标位置；
  // 下方放不下时改放到输入框上方，仍放不下就贴住窗口底边。
  // 只在弹窗打开时设置，避免位置设置残留到后面别的窗口上。
  if (ImGui::IsPopupOpen("calendar")) {
    const float height = with_time ? Px(560) : Px(400);
    const float bottom = ImGui::GetMainViewport()->WorkPos.y +
                         ImGui::GetMainViewport()->WorkSize.y;
    const ImVec2 rect_min = ImGui::GetItemRectMin();
    const ImVec2 rect_max = ImGui::GetItemRectMax();
    float y = rect_max.y + Px(4);
    if (y + height > bottom) {
      y = std::max(rect_min.y - Px(4) - height, Px(4));
      y = std::min(y, bottom - height - Px(4));
    }
    ImGui::SetNextWindowPos(ImVec2(rect_max.x, y), ImGuiCond_Appearing,
                            ImVec2(1.0f, 0.0f));
  }

  if (ImGui::BeginPopup("calendar")) {
    const DateParts now = Split(today);
    DateParts picked = has_selected ? Split(selected) : DateParts();
    if (!has_selected) picked.hour = 9;
    int shown = storage->GetInt(month_key, now.year * 12 + now.month - 1);
    const int year = shown / 12;
    const int month = shown % 12 + 1;
    const float cell = Px(34);
    const float grid = cell * 7 + ImGui::GetStyle().ItemSpacing.x * 6;

    // 标题行：上一月、年月、下一月。
    if (GhostButton("‹", ImVec2(cell, 0))) --shown;
    char title[32];
    snprintf(title, sizeof(title), "%d 年 %d 月", year, month);
    ImGui::SameLine((grid - ImGui::CalcTextSize(title).x) * 0.5f +
                    ImGui::GetStyle().WindowPadding.x);
    ImGui::TextUnformatted(title);
    ImGui::SameLine(grid - cell + ImGui::GetStyle().WindowPadding.x);
    if (GhostButton("›", ImVec2(cell, 0))) ++shown;
    storage->SetInt(month_key, shown);

    // 星期标题，周一开头。
    const char* weekdays[] = {"一", "二", "三", "四", "五", "六", "日"};
    const float x0 = ImGui::GetCursorPosX();
    for (int i = 0; i < 7; ++i) {
      if (i > 0) ImGui::SameLine();
      ImGui::SetCursorPosX(x0 + i * (cell + ImGui::GetStyle().ItemSpacing.x) +
                           (cell - ImGui::CalcTextSize(weekdays[i]).x) * 0.5f);
      Muted(weekdays[i]);
    }

    const int offset = WeekdayIndex(MakeTime(year, month, 1, 0, 0));
    const int days = DaysInMonth(year, month);
    const int rows = (offset + days + 6) / 7;
    bool close = false;
    for (int index = 0; index < rows * 7; ++index) {
      if (index % 7 != 0) ImGui::SameLine();
      const int day = index - offset + 1;
      if (day < 1 || day > days) {
        ImGui::Dummy(ImVec2(cell, cell));
        continue;
      }
      const bool is_selected = has_selected && picked.year == year &&
                               picked.month == month && picked.day == day;
      const bool is_today =
          now.year == year && now.month == month && now.day == day;
      ImGui::PushID(day);
      if (DayCell(day, is_selected, is_today, cell)) {
        picked.year = year;
        picked.month = month;
        picked.day = day;
        Write(buffer, size, picked, with_time);
        changed = true;
        if (!with_time) close = true;
      }
      ImGui::PopID();
    }

    if (with_time) {
      // 常用时间和时、分滑块，修改后立即写回输入框。
      ImGui::Separator();
      Muted("时间");
      DateParts base = picked;
      if (base.year == 0) {
        base.year = now.year;
        base.month = now.month;
        base.day = now.day;
      }
      const int presets[][2] = {{9, 0}, {12, 0}, {14, 0},
                                {18, 30}, {19, 0}, {20, 0}};
      for (size_t i = 0; i < sizeof(presets) / sizeof(presets[0]); ++i) {
        if (i > 0) ImGui::SameLine(0, Px(4));
        char label[8];
        snprintf(label, sizeof(label), "%02d:%02d", presets[i][0],
                 presets[i][1]);
        if (GhostButton(label)) {
          base.hour = presets[i][0];
          base.minute = presets[i][1];
          Write(buffer, size, base, true);
          changed = true;
        }
      }
      int hour = base.hour;
      int minute = base.minute;
      ImGui::SetNextItemWidth(grid);
      const bool hour_changed =
          ImGui::SliderInt("##hour", &hour, 0, 23, "%02d 时");
      ImGui::SetNextItemWidth(grid);
      const bool minute_changed =
          ImGui::SliderInt("##minute", &minute, 0, 59, "%02d 分");
      if (hour_changed || minute_changed) {
        base.hour = hour;
        base.minute = minute / 5 * 5;  // 分钟按 5 分钟取整，方便选择
        Write(buffer, size, base, true);
        changed = true;
      }
    }

    // 底部快捷按钮。
    ImGui::Separator();
    if (GhostButton("今天")) {
      DateParts value = picked;
      if (!has_selected) value.hour = 9;
      value.year = now.year;
      value.month = now.month;
      value.day = now.day;
      Write(buffer, size, value, with_time);
      changed = true;
      if (!with_time) close = true;
    }
    ImGui::SameLine();
    if (GhostButton("清空")) {
      buffer[0] = '\0';
      changed = true;
      close = true;
    }
    if (with_time) {
      ImGui::SameLine();
      if (FilledButton("完成", Tone::kBlue)) close = true;
    }
    if (close) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
  }
  ImGui::PopID();
  return changed;
}

}  // namespace ui
}  // namespace ticketing
