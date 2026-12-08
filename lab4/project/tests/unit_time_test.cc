// Copyright 2026 R
// 单元测试：时间工具（common/time_util）。
// 被测子功能为时间解析 ParseTime，以及同一模块中的 MakeTime、FormatTime、
// FormatShort、WeekdayName、ChinaNow 和 Clock。用例按等价类和边界值设计：
// 合法格式、只有日期、闰年与非闰年 2 月 29 日、月份 / 日期 / 小时 / 分钟的
// 上下边界、分隔符错误、长度不对、非数字字符，以及 1970 年之前的时间。
#include <gtest/gtest.h>

#include <cstdint>
#include <ctime>
#include <string>

#include "common/time_util.h"

namespace ticketing {
namespace {

// 解析成功时返回得到的时间，失败时返回 -1 并检查 out 未被修改。
Time ParseOr(const std::string& text) {
  Time out = -1;
  const bool ok = ParseTime(text, &out);
  if (!ok) EXPECT_EQ(out, -1) << "解析失败时不应修改输出：" << text;
  return ok ? out : -1;
}

TEST(ParseTime, AcceptsDateAndTime) {
  EXPECT_EQ(ParseOr("2026-11-05 19:00"), MakeTime(2026, 11, 5, 19, 0));
  EXPECT_EQ(ParseOr("1970-01-01 00:00"), 0);
}

TEST(ParseTime, DateOnlyMeansMidnight) {
  EXPECT_EQ(ParseOr("2026-11-05"), MakeTime(2026, 11, 5, 0, 0));
}

TEST(ParseTime, LeapDayOnlyInLeapYears) {
  EXPECT_NE(ParseOr("2024-02-29"), -1);  // 能被 4 整除
  EXPECT_NE(ParseOr("2000-02-29"), -1);  // 能被 400 整除
  EXPECT_EQ(ParseOr("2026-02-29"), -1);  // 平年
  EXPECT_EQ(ParseOr("1900-02-29"), -1);  // 能被 100 整除但不能被 400 整除
}

TEST(ParseTime, MonthBounds) {
  EXPECT_NE(ParseOr("2026-01-15"), -1);
  EXPECT_NE(ParseOr("2026-12-15"), -1);
  EXPECT_EQ(ParseOr("2026-00-15"), -1);
  EXPECT_EQ(ParseOr("2026-13-15"), -1);
}

TEST(ParseTime, DayBounds) {
  EXPECT_NE(ParseOr("2026-01-31"), -1);
  EXPECT_EQ(ParseOr("2026-01-00"), -1);
  EXPECT_EQ(ParseOr("2026-01-32"), -1);
  EXPECT_EQ(ParseOr("2026-04-31"), -1);  // 4 月只有 30 天
  EXPECT_NE(ParseOr("2026-04-30"), -1);
}

TEST(ParseTime, HourAndMinuteBounds) {
  EXPECT_EQ(ParseOr("2026-11-05 23:59"), MakeTime(2026, 11, 5, 23, 59));
  EXPECT_EQ(ParseOr("2026-11-05 24:00"), -1);
  EXPECT_EQ(ParseOr("2026-11-05 12:60"), -1);
  EXPECT_EQ(ParseOr("2026-11-05 00:00"), MakeTime(2026, 11, 5, 0, 0));
}

TEST(ParseTime, RejectsWrongSeparators) {
  EXPECT_EQ(ParseOr("2026/11/05 19:00"), -1);
  EXPECT_EQ(ParseOr("2026-11-05T19:00"), -1);
  EXPECT_EQ(ParseOr("2026-11-05 19-00"), -1);
}

TEST(ParseTime, RejectsWrongLength) {
  EXPECT_EQ(ParseOr(""), -1);
  EXPECT_EQ(ParseOr("2026-11-5"), -1);         // 日期少一位
  EXPECT_EQ(ParseOr("26-11-05"), -1);          // 年份只有两位
  EXPECT_EQ(ParseOr("2026-11-05 9:00"), -1);   // 小时少一位
  EXPECT_EQ(ParseOr("2026-11-05 19:00 "), -1);  // 末尾多余空格
  EXPECT_EQ(ParseOr("2026-11-05 19:000"), -1);
  EXPECT_EQ(ParseOr("2026-11-05 "), -1);       // 有空格但没有时间
}

TEST(ParseTime, RejectsNonDigits) {
  EXPECT_EQ(ParseOr("abcd-11-05"), -1);
  EXPECT_EQ(ParseOr("2026-1a-05"), -1);
  EXPECT_EQ(ParseOr("2026-11-05 1x:00"), -1);
  EXPECT_EQ(ParseOr("２０２６-11-05"), -1);  // 全角数字
}

TEST(ParseTime, RoundTripsWithFormatTime) {
  for (int year : {1969, 1970, 2000, 2026, 2099}) {
    for (int month = 1; month <= 12; ++month) {
      const Time t = MakeTime(year, month, 28, 13, 7);
      Time parsed = 0;
      ASSERT_TRUE(ParseTime(FormatTime(t), &parsed)) << FormatTime(t);
      EXPECT_EQ(parsed, t);
    }
  }
}

TEST(FormatTime, FormatsBeforeAndAfterEpoch) {
  EXPECT_EQ(FormatTime(0), "1970-01-01 00:00");
  EXPECT_EQ(FormatTime(-1), "1969-12-31 23:59");
  EXPECT_EQ(FormatTime(MakeTime(2026, 11, 5, 19, 0)), "2026-11-05 19:00");
}

TEST(FormatShort, DropsYearAndUsesSlash) {
  EXPECT_EQ(FormatShort(MakeTime(2026, 11, 5, 19, 0)), "11/05 19:00");
}

TEST(WeekdayName, KnownDates) {
  EXPECT_STREQ(WeekdayName(0), "周四");                            // 1970-01-01
  EXPECT_STREQ(WeekdayName(MakeTime(2026, 11, 30, 12, 0)), "周一");
  EXPECT_STREQ(WeekdayName(MakeTime(2026, 12, 6, 23, 59)), "周日");
  EXPECT_STREQ(WeekdayName(-1), "周三");                           // 1969-12-31
}

TEST(ChinaNow, IsUtcPlusEightHours) {
  const int64_t utc_minutes = static_cast<int64_t>(std::time(nullptr)) / 60;
  const Time diff = ChinaNow() - utc_minutes;
  EXPECT_GE(diff, 8 * 60);
  EXPECT_LE(diff, 8 * 60 + 1);
}

TEST(Clock, SetAndAdvance) {
  Clock clock(MakeTime(2026, 11, 1, 10, 0));
  clock.Advance(kMinutesPerDay + 30);
  EXPECT_EQ(clock.Now(), MakeTime(2026, 11, 2, 10, 30));
  clock.Set(0);
  EXPECT_EQ(clock.Now(), 0);
}

}  // namespace
}  // namespace ticketing
