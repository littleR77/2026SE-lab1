// ESBMC 验证入口：对任意 16 个字符的输入调用 ParseTime。
// 性质：解析成功时得到的日期一定合法（月 1..12，日 1..31，时分在范围内）。
#include <cassert>
#include <string>
#include "../../../project/src/common/time_util.cc"

char nondet_char();
using namespace ticketing;

int main() {
  char buffer[17];
  for (int i = 0; i < 16; ++i) buffer[i] = nondet_char();
  buffer[16] = '\0';
  ticketing::Time t = 0;
  if (ticketing::ParseTime(std::string(buffer), &t)) {
    const int64_t days = FloorDiv(t, kMinutesPerDay);
    const int64_t minutes = t - days * ticketing::kMinutesPerDay;
    int y = 0, m = 0, d = 0;
    CivilFromDays(days, &y, &m, &d);
    assert(m >= 1 && m <= 12);
    assert(d >= 1 && d <= 31);
    assert(minutes >= 0 && minutes < 24 * 60);
  }
  return 0;
}
