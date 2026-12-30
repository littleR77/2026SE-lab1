// Copyright 2026 R
// libFuzzer 模糊测试入口：把输入当作一个 HTTP 请求，走完报文解析和接口处理。
//
// 输入中的 @A 和 @M 会换成管理员和普通账号的登录令牌，@B 换成初始化令牌，
// 这样变异出来的请求能通过认证，进入业务代码。
//   clang++ -std=c++17 -g -O1 -fsanitize=fuzzer,address,undefined -Isrc
//     <src 中除 api_main.cc 以外的服务端源码> tests/fuzz/fuzz_api.cc
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "api/api_service.h"
#include "common/json.h"
#include "http/request_parser.h"

namespace {

using ticketing::JsonMember;
using ticketing::JsonResult;
using ticketing::http::Request;
using ticketing::http::RequestParser;
using ticketing::http::Response;

constexpr char kBootstrapToken[] = "fuzz-bootstrap-token";

void Require(bool condition, const char* what) {
  if (condition) return;
  std::fprintf(stderr, "违反约定：%s\n", what);
  std::abort();
}

std::string Field(const std::string& body, const std::string& name) {
  std::vector<JsonMember> members;
  ParseJsonObject(body, &members);
  for (const JsonMember& member : members) {
    if (member.name == name) return member.text;
  }
  return "";
}

// 已经初始化，并且登录了两个账号的服务。
struct Target {
  Target() : path("/dev/shm/fuzz_api_" + std::to_string(getpid())) {
    std::remove(path.c_str());
    service = std::make_unique<ticketing::api::ApiService>(path,
                                                           kBootstrapToken);
    Require(service->Open().ok(), "打开数据文件");
    Send("/v1/bootstrap", "root_admin", kBootstrapToken);
    Send("/v1/accounts", "member", "");
    admin = Field(Send("/v1/auth/login", "root_admin", ""), "accessToken");
    member = Field(Send("/v1/auth/login", "member", ""), "accessToken");
    Require(!admin.empty() && !member.empty(), "登录");
  }
  std::string Send(const std::string& path_text, const std::string& name,
                   const std::string& token) {
    Request request;
    request.method = "POST";
    request.path = path_text;
    request.headers = {{"content-type", "application/json"},
                       {"authorization", "Bearer " + token}};
    request.body =
        "{\"username\":\"" + name + "\",\"password\":\"12345678\"}";
    return service->Handle(request).body;
  }

  std::string path;
  std::unique_ptr<ticketing::api::ApiService> service;
  std::string admin, member;
};

std::string Replace(std::string text, const std::string& from,
                    const std::string& to) {
  for (size_t at = text.find(from); at != std::string::npos;
       at = text.find(from, at + to.size())) {
    text.replace(at, from.size(), to);
  }
  return text;
}

void CheckResponse(const Response& response) {
  const std::string text = response.Serialize(true);
  Require(text.compare(0, 9, "HTTP/1.1 ") == 0, "状态行");
  Require(text.find("HTTP/1.1 " + std::to_string(response.status) +
                    " Error") == std::string::npos, "状态码没有名称");
  if (response.status == 204) {
    Require(response.body.empty(), "204 应当没有正文");
    return;
  }
  std::vector<JsonMember> members;
  Require(ParseJsonObject(response.body, &members) == JsonResult::kOk,
          "响应须为 JSON 对象");
  if (response.status >= 400) {
    Require(members.size() == 2 && members[0].name == "code" &&
                members[1].name == "message" && !members[1].text.empty(),
            "错误响应的字段");
  }
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  static std::unique_ptr<Target> target = std::make_unique<Target>();
  // 数据积累太多会越来越慢，也可能把令牌都登出，定期换一个新的。
  static int runs = 0;
  if (++runs % 2000 == 0) target = std::make_unique<Target>();

  std::string text(reinterpret_cast<const char*>(data), size);
  text = Replace(text, "@A", target->admin);
  text = Replace(text, "@M", target->member);
  text = Replace(text, "@B", kBootstrapToken);
  // 分两次送入，顺便检查数据在任意位置断开的情况。
  RequestParser parser;
  const size_t half = text.size() / 2;
  RequestParser::State state = parser.Feed(text.substr(0, half));
  if (state == RequestParser::State::kReading) {
    state = parser.Feed(text.substr(half));
  }
  if (state != RequestParser::State::kDone) return 0;
  CheckResponse(target->service->Handle(parser.request()));

  // 内存中的数据必须能原样保存和读回。
  ticketing::Store again;
  const std::string saved = target->service->system().store.Serialize();
  Require(again.Parse(saved).ok() && again.Serialize() == saved, "数据读回");
  return 0;
}
