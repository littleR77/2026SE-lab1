// ESBMC 验证入口：对任意 8 个字符的地址调用 SplitAddress。
// 性质：返回成功时端口一定在 1..65535 之间，主机名非空。
#include <cassert>
#include <string>
#include "../../../project/src/net/socket.cc"

char nondet_char();

int main() {
  char buffer[9];
  for (int i = 0; i < 8; ++i) buffer[i] = nondet_char();
  buffer[8] = '\0';
  std::string host;
  int port = 0;
  if (ticketing::net::SplitAddress(std::string(buffer), 7878, &host, &port)) {
    assert(port >= 1 && port <= 65535);
    assert(!host.empty());
  }
  return 0;
}
