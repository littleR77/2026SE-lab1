// ESBMC 验证入口（注入缺陷 1，对照实验）：用一个确定会走到泄漏分支的负时间值。
#include "../../injected/project/src/common/time_util.cc"
int main() {
  ticketing::FormatTime(-1000000000000LL);
  return 0;
}
