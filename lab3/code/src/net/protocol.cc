// Copyright 2026 R
#include "net/protocol.h"

#include <cstdlib>
#include <string>

namespace ticketing {
namespace net {
namespace {

constexpr char kMagic[] = "TKT1";

// 读出下一个以空格分隔的字段。
bool NextField(const std::string& line, size_t* pos, std::string* field) {
  if (*pos >= line.size()) return false;
  const size_t end = line.find(' ', *pos);
  *field = line.substr(*pos, end == std::string::npos ? std::string::npos
                                                      : end - *pos);
  *pos = end == std::string::npos ? line.size() : end + 1;
  return !field->empty();
}

bool IsNumber(const std::string& text) {
  return !text.empty() && text.size() <= 19 &&
         text.find_first_not_of("0123456789") == std::string::npos;
}

}  // namespace

bool SendPacket(Socket* socket, const Packet& packet) {
  const std::string header = std::string(kMagic) + " " + packet.command + " " +
                             std::to_string(packet.version) + " " +
                             std::to_string(packet.body.size()) + "\n";
  return socket->SendAll(header + packet.body);
}

bool ReceivePacket(Socket* socket, Packet* packet) {
  std::string line;
  if (!socket->ReceiveLine(&line, 200)) return false;
  size_t pos = 0;
  std::string magic, command, version, length;
  if (!NextField(line, &pos, &magic) || magic != kMagic ||
      !NextField(line, &pos, &command) || !NextField(line, &pos, &version) ||
      !NextField(line, &pos, &length) || !IsNumber(version) ||
      !IsNumber(length)) {
    return false;
  }
  const uint64_t size = std::strtoull(length.c_str(), nullptr, 10);
  if (size > kMaxBody) return false;
  packet->command = command;
  packet->version = std::strtoll(version.c_str(), nullptr, 10);
  return socket->ReceiveExact(static_cast<size_t>(size), &packet->body);
}

}  // namespace net
}  // namespace ticketing
