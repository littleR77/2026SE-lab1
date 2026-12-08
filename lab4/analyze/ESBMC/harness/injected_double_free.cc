// ESBMC 验证入口（注入缺陷 2）：对任意 16 个字符的输入调用 ParseTime。
#include <string>
#include "../../injected/project/src/common/time_util.cc"
char nondet_char();
int main() {
  char buffer[17];
  for (int i = 0; i < 16; ++i) buffer[i] = nondet_char();
  buffer[16] = '\0';
  ticketing::Time t = 0;
  ticketing::ParseTime(std::string(buffer), &t);
  return 0;
}
