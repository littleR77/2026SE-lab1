// Copyright 2026 R
// 客户端与服务器之间的报文格式。每个报文是一行文字头加一段正文：
//   TKT1 <命令> <数据版本> <正文字节数>\n<正文>
// 命令：
//   GET  <本地版本>        服务器版本相同回 SAME，否则回 DATA 和全部数据
//   PUT  <修改所基于的版本> 正文为修改后的全部数据；
//                          版本仍是最新则保存并回 OK <新版本>，
//                          否则回 CONFLICT 和最新数据，由客户端重做
//   ERROR                  正文为错误原因
#ifndef NET_PROTOCOL_H_
#define NET_PROTOCOL_H_

#include <cstdint>
#include <string>

#include "net/socket.h"

namespace ticketing {
namespace net {

constexpr int kDefaultPort = 7878;
constexpr char kDefaultServer[] = "127.0.0.1:7878";
// 正文上限，防止收到异常报文时占满内存。
constexpr size_t kMaxBody = 64u * 1024 * 1024;

struct Packet {
  std::string command;
  int64_t version = 0;
  std::string body;
};

bool SendPacket(Socket* socket, const Packet& packet);
bool ReceivePacket(Socket* socket, Packet* packet);

}  // namespace net
}  // namespace ticketing

#endif  // NET_PROTOCOL_H_
