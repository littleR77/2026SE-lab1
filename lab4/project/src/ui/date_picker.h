// Copyright 2026 R
// 日期选择：输入框右侧的日历按钮，点开后可在月历中点选日期，
// 也可以选常用时间，省去手动输入 "2026-11-05 19:00" 的麻烦。
#ifndef UI_DATE_PICKER_H_
#define UI_DATE_PICKER_H_

#include <cstddef>

#include "domain/model.h"

namespace ticketing {
namespace ui {

// 带日历按钮的日期输入框，总宽度为 width，仍然可以直接手动输入。
// with_time 为 false 时缓冲区格式为 "YYYY-MM-DD"；为 true 时为
// "YYYY-MM-DD HH:MM"，点选日期会保留原来的时间（原来没有时取 09:00）。
// today 为模拟时钟的当前时间，用于高亮“今天”和“今天”快捷按钮。
// 返回本帧内容是否被修改（手动输入或从日历选择）。
bool DateField(const char* id, const char* hint, char* buffer, size_t size,
               float width, Time today, bool with_time);

}  // namespace ui
}  // namespace ticketing

#endif  // UI_DATE_PICKER_H_
