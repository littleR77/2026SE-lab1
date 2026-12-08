// ESBMC 验证入口：直接包含被测源文件，让匿名命名空间里的函数也能被验证。
#include <cassert>
#include <cstdint>
#include "../../../project/src/common/time_util.cc"

int64_t nondet_int64();
int nondet_int();

using namespace ticketing;

int main() {
  // 性质 1：任意时间值求星期，数组下标都不越界。
  const Time t = nondet_int64();
  const char* name = WeekdayName(t);
  assert(name != nullptr);

  // 性质 2：合法日期经过 天数 <-> 日期 往返换算保持不变。
  int y = nondet_int(), m = nondet_int(), d = nondet_int();
  __ESBMC_assume(y >= 1 && y <= 9999 && m >= 1 && m <= 12 && d >= 1 && d <= 28);
  int y2 = 0, m2 = 0, d2 = 0;
  CivilFromDays(DaysFromCivil(y, m, d), &y2, &m2, &d2);
  assert(y2 == y && m2 == m && d2 == d);
  return 0;
}
