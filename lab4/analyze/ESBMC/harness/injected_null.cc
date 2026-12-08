// ESBMC 验证入口（注入缺陷 3）：任意时间值调用 WeekdayName。
#include "../../injected/project/src/common/time_util.cc"
int64_t nondet_int64();
int main() {
  ticketing::WeekdayName(nondet_int64());
  return 0;
}
