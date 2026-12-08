// ESBMC 验证入口（注入缺陷 1）：任意时间值调用 FormatTime，检查内存泄漏。
#include "../../injected/project/src/common/time_util.cc"
int64_t nondet_int64();
int main() {
  ticketing::FormatTime(nondet_int64());
  return 0;
}
