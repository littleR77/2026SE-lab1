// ESBMC 验证入口：不限制参数范围，直接调用 MakeTime。
#include <cassert>
#include "../../../project/src/common/time_util.cc"

int nondet_int();

int main() {
  const int y = nondet_int(), m = nondet_int(), d = nondet_int();
  const int h = nondet_int(), mi = nondet_int();
  ticketing::Time t = ticketing::MakeTime(y, m, d, h, mi);
  (void)t;
  return 0;
}
