// Copyright 2026 R
// 实验五：公共接口的测试。大部分用例直接调用 ApiService，
// 最后几个用例通过真实的 TCP 连接检查服务器。
#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <chrono>  // NOLINT(build/c++11)
#include <filesystem>  // NOLINT(build/c++17)
#include <memory>
#include <string>
#include <thread>  // NOLINT(build/c++11)
#include <vector>

#include "api/api_service.h"
#include "common/file_util.h"
#include "common/json.h"
#include "http/http_server.h"
#include "http/request_parser.h"
#include "net/socket.h"

namespace ticketing {
namespace {

namespace fs = std::filesystem;

constexpr char kBootstrapToken[] = "test-only-bootstrap-token-0123456789";
constexpr char kPassword[] = "Test#2027 票 ";
constexpr char kJson[] = "application/json";

// 取出 JSON 对象最外层的一个字段。
std::string Field(const std::string& body, const std::string& name) {
  std::vector<JsonMember> members;
  ParseJsonObject(body, &members);
  for (const JsonMember& member : members) {
    if (member.name == name) return member.text;
  }
  return "";
}

std::string HeaderOf(const http::Response& response, const std::string& name) {
  for (const auto& header : response.headers) {
    if (header.first == name) return header.second;
  }
  return "";
}

std::string Credentials(const std::string& username,
                        const std::string& password = kPassword) {
  return "{\"username\":" + JsonQuote(username) +
         ",\"password\":" + JsonQuote(password) + "}";
}

std::string Access(const std::string& role, const std::string& status) {
  return "{\"role\":" + JsonQuote(role) + ",\"status\":" + JsonQuote(status) +
         "}";
}

class ApiTest : public ::testing::Test {
 protected:
  void SetUp() override {
    const auto* info = ::testing::UnitTest::GetInstance()->current_test_info();
    dir_ = fs::temp_directory_path() /
           (std::string("lab5_api_test_") + info->name());
    fs::remove_all(dir_);
    fs::create_directories(dir_);
    Restart();
  }
  void TearDown() override {
    service_.reset();
    fs::remove_all(dir_);
  }

  // 重新打开同一个数据文件，相当于重建容器。
  void Restart() {
    service_ = std::make_unique<api::ApiService>(DataPath(), kBootstrapToken);
    EXPECT_TRUE(service_->Open().ok());
  }
  std::string DataPath() const { return (dir_ / "ticketing.txt").string(); }

  http::Response Send(const std::string& method, const std::string& target,
                      const std::string& token = "",
                      const std::string& body = "",
                      const std::string& media = kJson) {
    std::string text = method + " " + target + " HTTP/1.1\r\nHost: x\r\n";
    if (!token.empty()) text += "Authorization: Bearer " + token + "\r\n";
    if (!body.empty()) {
      if (!media.empty()) text += "Content-Type: " + media + "\r\n";
      text += "Content-Length: " + std::to_string(body.size()) + "\r\n";
    }
    http::RequestParser parser;
    EXPECT_EQ(parser.Feed(text + "\r\n" + body),
              http::RequestParser::State::kDone);
    return service_->Handle(parser.request());
  }

  // 发送请求并核对状态码和错误码，返回响应正文。
  std::string Expect(int status, const std::string& code,
                     const http::Response& response) {
    EXPECT_EQ(response.status, status) << response.body;
    if (!code.empty()) {
      EXPECT_EQ(Field(response.body, "code"), code);
      EXPECT_NE(Field(response.body, "message"), "");
    }
    if (status == 401) {
      EXPECT_EQ(HeaderOf(response, "WWW-Authenticate"),
                code == "INVALID_CREDENTIALS"
                    ? "CourseLogin realm=\"common-v1\""
                    : "Bearer");
    }
    return response.body;
  }

  // 初始化平台并登录管理员，再注册并登录一个普通账号。
  void Prepare() {
    admin_ = Expect(201, "", Send("POST", "/v1/bootstrap", kBootstrapToken,
                                  Credentials("root_admin")));
    admin_token_ = Login("root_admin");
    member_ = Expect(201, "", Send("POST", "/v1/accounts", "",
                                   Credentials("member")));
    member_token_ = Login("member");
  }
  std::string Login(const std::string& username) {
    return Field(Expect(200, "", Send("POST", "/v1/auth/login", "",
                                      Credentials(username))),
                 "accessToken");
  }
  std::string AddItem(int value) {
    return Field(
        Expect(201, "", Send("POST", "/v1/item", admin_token_,
                             "{\"value\":" + std::to_string(value) + "}")),
        "id");
  }

  fs::path dir_;
  std::unique_ptr<api::ApiService> service_;
  std::string admin_, admin_token_, member_, member_token_;
};

TEST_F(ApiTest, StartsEmptyAndInitializesOnce) {
  EXPECT_EQ(Send("GET", "/v1/ready").body,
            "{\"ready\":true,\"contract\":\"common-v1\",\"project\":\"events\","
            "\"initialized\":false}");
  EXPECT_TRUE(service_->system().store.data().users.empty());
  // 初始化之前不能注册，也没有账号可以登录。
  Expect(409, "NOT_INITIALIZED",
         Send("POST", "/v1/accounts", "", Credentials("member")));
  Expect(401, "INVALID_CREDENTIALS",
         Send("POST", "/v1/auth/login", "", Credentials("member")));
  // 先核对令牌，再看正文。
  Expect(401, "UNAUTHENTICATED", Send("POST", "/v1/bootstrap", "", "{"));
  Expect(401, "UNAUTHENTICATED",
         Send("POST", "/v1/bootstrap", "wrong", Credentials("root_admin")));
  Expect(400, "INVALID_JSON",
         Send("POST", "/v1/bootstrap", kBootstrapToken, "{"));
  Expect(422, "INVALID_REQUEST",
         Send("POST", "/v1/bootstrap", kBootstrapToken, "{}"));

  Prepare();
  EXPECT_EQ(admin_, "{\"id\":\"" + Field(admin_, "id") +
                        "\",\"username\":\"root_admin\",\"displayName\":"
                        "\"课程业务管理员\",\"role\":\"admin\","
                        "\"status\":\"active\"}");
  EXPECT_EQ(Send("GET", "/v1/me", admin_token_).body, admin_);
  EXPECT_NE(Send("GET", "/v1/ready").body.find("\"initialized\":true"),
            std::string::npos);
  Expect(409, "ALREADY_INITIALIZED",
         Send("POST", "/v1/bootstrap", kBootstrapToken,
              Credentials("another_admin")));
  // 初始化令牌不能当作登录令牌，登录令牌也不能用来初始化。
  Expect(401, "UNAUTHENTICATED", Send("GET", "/v1/me", kBootstrapToken));
  Expect(401, "UNAUTHENTICATED",
         Send("POST", "/v1/bootstrap", admin_token_, Credentials("other")));
}

TEST_F(ApiTest, EmptyBootstrapTokenNeverMatches) {
  service_ = std::make_unique<api::ApiService>(DataPath(), "");
  ASSERT_TRUE(service_->Open().ok());
  Expect(401, "UNAUTHENTICATED",
         Send("POST", "/v1/bootstrap", "", Credentials("root_admin")));
}

TEST_F(ApiTest, ValidatesRegistration) {
  Prepare();
  EXPECT_EQ(Field(member_, "displayName"), "member");
  EXPECT_EQ(Field(member_, "role"), "participant");
  Expect(409, "USERNAME_TAKEN",
         Send("POST", "/v1/accounts", "", Credentials("member")));

  auto spaces = [](int count) { return std::string(count, 'a'); };
  std::vector<std::string> bad_bodies = {
      "{}",
      "[]",
      "null",
      "{\"username\":\"abc\"}",
      "{\"password\":\"12345678\"}",
      "{\"username\":1,\"password\":\"12345678\"}",
      "{\"username\":\"abc\",\"password\":null}",
      "{\"username\":\"abc\",\"password\":\"12345678\",\"role\":\"admin\"}",
      "{\"username\":\"abc\",\"password\":\"12345678\",\"status\":\"active\"}",
      "{\"username\":\"abc\",\"password\":\"12345678\",\"displayName\":null}",
      "{\"username\":\"abc\",\"password\":\"12345678\",\"displayName\":\"\"}",
      "{\"username\":\"abc\",\"password\":\"12345678\",\"displayName\":\" \"}",
      "{\"username\":\"abc\",\"password\":\"12345678\","
      "\"displayName\":\"a\\nb\"}",
      "{\"username\":\"abc\",\"password\":\"12345678\","
      "\"displayName\":\"\\u007f\"}",
      "{\"username\":\"abc\",\"password\":\"1234567\\ud800\"}",
      Credentials("abc", "1234567"),
      Credentials("abc", spaces(129)),
      Credentials("abc", "票票票票票票票"),
  };
  for (const char* name : {"", "ab", "Abc", "1bc", "_bc", "a b", "ab票",
                           "abc\n", "abcdefghijklmnopqrstuvwxyz1234567"}) {
    bad_bodies.push_back(Credentials(name));
  }
  for (const std::string& body : bad_bodies) {
    EXPECT_EQ(Send("POST", "/v1/accounts", "", body).status, 422) << body;
  }
  EXPECT_EQ(service_->system().store.data().users.size(), 2u);

  // 边界上的合法取值。
  std::string long_name = "票";
  for (int i = 1; i < 80; ++i) long_name += "🚀";
  Expect(201, "",
         Send("POST", "/v1/accounts", "",
              "{\"username\":\"a.b\",\"password\":\"票票票票票票票票\","
              "\"displayName\":" + JsonQuote(long_name) + "}"));
  Expect(201, "", Send("POST", "/v1/accounts", "",
                       Credentials("abcdefghijklmnopqrstuvwxyz_.-123",
                                   spaces(128))));
  Expect(422, "INVALID_REQUEST",
         Send("POST", "/v1/accounts", "",
              "{\"username\":\"abc\",\"password\":\"12345678\","
              "\"displayName\":" + JsonQuote(long_name + "a") + "}"));
}

TEST_F(ApiTest, ChecksMediaTypeAndJson) {
  Prepare();
  const std::string body = Credentials("member");
  for (const char* media :
       {"application/json", "Application/JSON; charset=UTF-8",
        "application/json;charset=\"utf-8\"", "application/json; v=1"}) {
    EXPECT_EQ(Send("POST", "/v1/auth/login", "", body, media).status, 200)
        << media;
  }
  for (const char* media :
       {"", "text/plain", "application/x-www-form-urlencoded",
        "application/json-patch+json", "application/json; charset=gbk"}) {
    Expect(415, "UNSUPPORTED_MEDIA_TYPE",
           Send("POST", "/v1/auth/login", "", body, media));
  }
  Expect(400, "INVALID_JSON",
         Send("POST", "/v1/auth/login", "",
              "{\"username\":\"member\",\"username\":\"member\","
              "\"password\":\"12345678\"}"));
}

TEST_F(ApiTest, ManagesLoginTokens) {
  Prepare();
  const std::string second = Login("member");
  EXPECT_NE(second, member_token_);
  Expect(401, "INVALID_CREDENTIALS",
         Send("POST", "/v1/auth/login", "",
              Credentials("member", "wrong password")));
  Expect(401, "INVALID_CREDENTIALS",
         Send("POST", "/v1/auth/login", "", Credentials("nobody")));
  // 密码按原值比较，末尾的空格也算。
  Expect(401, "INVALID_CREDENTIALS",
         Send("POST", "/v1/auth/login", "",
              Credentials("member", "Test#2027 票")));

  const http::Response logout = Send("POST", "/v1/auth/logout", member_token_);
  EXPECT_EQ(logout.status, 204);
  EXPECT_EQ(logout.body, "");
  Expect(401, "UNAUTHENTICATED", Send("GET", "/v1/me", member_token_));
  Expect(401, "UNAUTHENTICATED",
         Send("POST", "/v1/auth/logout", member_token_));
  // 其他会话不受影响。
  EXPECT_EQ(Send("GET", "/v1/me", second).body, member_);
}

TEST_F(ApiTest, UpdatesAccountAccess) {
  Prepare();
  const std::string path = "/v1/accounts/" + Field(member_, "id") + "/access";
  const std::string admin_path =
      "/v1/accounts/" + Field(admin_, "id") + "/access";
  // 顺序：令牌、权限、受保护的账号，最后才是正文。
  Expect(401, "UNAUTHENTICATED", Send("PUT", path, "", "{"));
  Expect(403, "FORBIDDEN", Send("PUT", path, member_token_, "{"));
  Expect(403, "FORBIDDEN", Send("PUT", admin_path, admin_token_, "{"));
  Expect(400, "INVALID_JSON", Send("PUT", path, admin_token_, "{"));
  for (const std::string& body :
       {std::string("{}"), std::string("{\"role\":\"admin\"}"),
        Access("", "active"), Access("guest", "active"),
        Access("Admin", "active"), Access("admin", "deleted"),
        std::string("{\"role\":\"admin\",\"status\":true}"),
        std::string("{\"role\":\"admin\",\"status\":\"active\",\"x\":1}")}) {
    Expect(422, "INVALID_REQUEST", Send("PUT", path, admin_token_, body));
  }
  for (const char* id : {"U999", "nobody", "U0", "U01", "T1"}) {
    Expect(404, "NOT_FOUND",
           Send("PUT", std::string("/v1/accounts/") + id + "/access",
                admin_token_, Access("admin", "active")));
  }
  Expect(422, "INVALID_REQUEST",
         Send("PUT", "/v1/accounts/-x/access", admin_token_,
              Access("admin", "active")));

  // 没有实际变化：令牌继续有效。
  Expect(200, "", Send("PUT", path, admin_token_,
                       Access("participant", "active")));
  EXPECT_EQ(Send("GET", "/v1/me", member_token_).status, 200);
  // 升为管理员：旧令牌失效，重新登录后才有新权限。
  Expect(200, "", Send("PUT", path, admin_token_, Access("admin", "active")));
  Expect(401, "UNAUTHENTICATED", Send("GET", "/v1/me", member_token_));
  const std::string promoted = Login("member");
  EXPECT_EQ(Send("GET", "/v1/accounts", promoted).status, 200);
  // 新管理员也不能修改初始管理员或本人。
  Expect(403, "FORBIDDEN", Send("PUT", admin_path, promoted,
                                Access("participant", "active")));
  Expect(403, "FORBIDDEN",
         Send("PUT", path, promoted, Access("participant", "active")));

  // 停用：不能登录，但仍占用用户名，列表中也还在；重新启用不会恢复旧令牌。
  Expect(200, "", Send("PUT", path, admin_token_, Access("admin", "disabled")));
  Expect(401, "UNAUTHENTICATED", Send("GET", "/v1/me", promoted));
  Expect(401, "INVALID_CREDENTIALS",
         Send("POST", "/v1/auth/login", "", Credentials("member")));
  Expect(409, "USERNAME_TAKEN",
         Send("POST", "/v1/accounts", "", Credentials("member")));
  EXPECT_NE(Send("GET", "/v1/accounts", admin_token_)
                .body.find("\"status\":\"disabled\""), std::string::npos);
  Expect(200, "", Send("PUT", path, admin_token_, Access("admin", "active")));
  Expect(401, "UNAUTHENTICATED", Send("GET", "/v1/me", promoted));
  Login("member");
}

TEST_F(ApiTest, ListsAccountsInAsciiOrder) {
  Prepare();
  for (int i = 0; i < 12; ++i) {
    Expect(201, "", Send("POST", "/v1/accounts", "",
                         Credentials("user" + std::to_string(i))));
  }
  Expect(401, "UNAUTHENTICATED", Send("GET", "/v1/accounts"));
  Expect(403, "FORBIDDEN", Send("GET", "/v1/accounts", member_token_));
  const std::string body = Send("GET", "/v1/accounts", admin_token_).body;
  std::vector<std::string> ids;
  for (size_t at = body.find("\"id\":\""); at != std::string::npos;
       at = body.find("\"id\":\"", at + 1)) {
    ids.push_back(body.substr(at + 6, body.find('"', at + 6) - at - 6));
  }
  EXPECT_EQ(ids.size(), 14u);
  EXPECT_TRUE(std::is_sorted(ids.begin(), ids.end())) << body;
}

TEST_F(ApiTest, ManagesItems) {
  Prepare();
  EXPECT_EQ(Send("GET", "/v1/item", member_token_).body, "{\"items\":[]}");
  const std::string first = AddItem(990);
  const std::string second = AddItem(990);
  EXPECT_NE(first, second);
  EXPECT_EQ(Send("GET", "/v1/item", member_token_).body,
            "{\"items\":[{\"id\":\"" + first + "\",\"value\":990},{\"id\":\"" +
                second + "\",\"value\":990}]}");

  // 普通账号只能查询。
  const std::string one = "/v1/item?id=" + first;
  Expect(403, "FORBIDDEN", Send("POST", "/v1/item", member_token_, "{"));
  Expect(403, "FORBIDDEN",
         Send("PATCH", one, member_token_, "{\"value\":1200}"));
  Expect(403, "FORBIDDEN", Send("DELETE", one, member_token_));
  EXPECT_EQ(Send("GET", one, member_token_).body,
            "{\"id\":\"" + first + "\",\"value\":990}");

  EXPECT_EQ(Send("PATCH", one, admin_token_, "{\"value\":1.2e3}").body,
            "{\"id\":\"" + first + "\",\"value\":1200}");
  EXPECT_EQ(Send("PATCH", one, admin_token_, "{\"value\":0}").body,
            "{\"id\":\"" + first + "\",\"value\":0}");
  EXPECT_EQ(Send("GET", "/v1/item?id=" + second, admin_token_).body,
            "{\"id\":\"" + second + "\",\"value\":990}");

  EXPECT_EQ(Send("DELETE", "/v1/item?id=" + second, admin_token_).status, 204);
  for (const char* method : {"GET", "PATCH", "DELETE"}) {
    Expect(404, "NOT_FOUND", Send(method, "/v1/item?id=" + second,
                                  admin_token_, "{\"value\":1}"));
  }
  EXPECT_EQ(Send("GET", "/v1/item", admin_token_).body,
            "{\"items\":[{\"id\":\"" + first + "\",\"value\":0}]}");
  EXPECT_NE(AddItem(1), second);  // 编号不会复用
}

TEST_F(ApiTest, ValidatesItemRequests) {
  Prepare();
  const std::string id = AddItem(990);
  for (const char* body :
       {"{}", "{\"value\":null}", "{\"value\":\"990\"}", "{\"value\":true}",
        "{\"value\":9.9}", "{\"value\":-1}", "{\"value\":1000001}",
        "{\"value\":[990]}", "{\"value\":{}}", "{\"price\":990}",
        "{\"value\":990,\"x\":1}", "[990]", "990"}) {
    Expect(422, "INVALID_REQUEST",
           Send("POST", "/v1/item", admin_token_, body));
    Expect(422, "INVALID_REQUEST",
           Send("PATCH", "/v1/item?id=" + id, admin_token_, body));
  }
  Expect(400, "INVALID_JSON", Send("POST", "/v1/item", admin_token_,
                                   "{\"value\":1,\"value\":2}"));
  // 查询参数：缺少、为空、重复、未知、格式不对。
  for (const std::string& target :
       {std::string("/v1/item?id="), std::string("/v1/item?id"),
        "/v1/item?id=" + id + "&id=" + id, "/v1/item?id=" + id + "&x=1",
        std::string("/v1/item?x=1"), std::string("/v1/item?id=a%20b"),
        std::string("/v1/item?id=%zz"), std::string("/v1/item?id=_1"),
        "/v1/item?id=" + std::string(65, 'a')}) {
    for (const char* method : {"GET", "PATCH", "DELETE"}) {
      Expect(422, "INVALID_REQUEST",
             Send(method, target, admin_token_, "{\"value\":1}"));
    }
  }
  Expect(422, "INVALID_REQUEST",
         Send("PATCH", "/v1/item", admin_token_, "{\"value\":1}"));
  Expect(422, "INVALID_REQUEST", Send("DELETE", "/v1/item", admin_token_));
  Expect(422, "INVALID_REQUEST",
         Send("POST", "/v1/item?id=" + id, admin_token_, "{\"value\":1}"));
  // 空的查询串等于没有参数，进入正文检查。
  Expect(400, "INVALID_JSON", Send("POST", "/v1/item?&", admin_token_, "{"));
  for (const char* other : {"T999", "U1", "T01", "missing"}) {
    Expect(404, "NOT_FOUND",
           Send("GET", std::string("/v1/item?id=") + other, admin_token_));
  }
  // 没有登录时，无论参数和正文如何都返回 401。
  for (const char* method : {"GET", "POST", "PATCH", "DELETE"}) {
    Expect(401, "UNAUTHENTICATED", Send(method, "/v1/item?x=1", "", "{"));
  }
  EXPECT_EQ(Send("GET", "/v1/item", admin_token_).body,
            "{\"items\":[{\"id\":\"" + id + "\",\"value\":990}]}");
}

TEST_F(ApiTest, HandlesUnknownPathsAndMethods) {
  Expect(404, "NOT_FOUND", Send("GET", "/"));
  Expect(404, "NOT_FOUND", Send("GET", "/v1/item/"));
  Expect(404, "NOT_FOUND", Send("GET", "/v1/accounts/U1"));
  const http::Response response = Send("PUT", "/v1/item");
  Expect(405, "METHOD_NOT_ALLOWED", response);
  EXPECT_EQ(HeaderOf(response, "Allow"), "POST, GET, PATCH, DELETE");
  EXPECT_EQ(Send("HEAD", "/v1/ready").status, 200);
  EXPECT_EQ(Send("GET", "/v1/%72eady").status, 200);
}

TEST_F(ApiTest, KeepsDataAfterRestart) {
  Prepare();
  const std::string first = AddItem(990);
  const std::string second = AddItem(350);
  Send("PATCH", "/v1/item?id=" + first, admin_token_, "{\"value\":1200}");
  Send("DELETE", "/v1/item?id=" + second, admin_token_);

  Restart();
  EXPECT_NE(Send("GET", "/v1/ready").body.find("\"initialized\":true"),
            std::string::npos);
  Expect(409, "ALREADY_INITIALIZED",
         Send("POST", "/v1/bootstrap", kBootstrapToken, Credentials("other")));
  Expect(401, "UNAUTHENTICATED", Send("GET", "/v1/me", admin_token_));
  admin_token_ = Login("root_admin");
  EXPECT_EQ(Send("GET", "/v1/me", admin_token_).body, admin_);
  EXPECT_EQ(Send("GET", "/v1/me", Login("member")).body, member_);
  EXPECT_EQ(Send("GET", "/v1/item", admin_token_).body,
            "{\"items\":[{\"id\":\"" + first + "\",\"value\":1200}]}");
  const std::string third = AddItem(1);
  EXPECT_NE(third, first);
  EXPECT_NE(third, second);
}

TEST_F(ApiTest, RollsBackWhenDiskIsUnavailable) {
  Prepare();
  const std::string id = AddItem(990);
  const std::string item = "/v1/item?id=" + id;
  const std::string access =
      "/v1/accounts/" + Field(member_, "id") + "/access";
  const std::string before = service_->system().store.Serialize();

  // 数据目录暂时不可用：写操作全部失败，内存中的数据和令牌都不变。
  const fs::path moved = dir_.string() + "_moved";
  fs::remove_all(moved);
  fs::rename(dir_, moved);
  Expect(503, "NOT_READY",
         Send("POST", "/v1/item", admin_token_, "{\"value\":1}"));
  Expect(503, "NOT_READY",
         Send("POST", "/v1/accounts", "", Credentials("newcomer")));
  Expect(503, "NOT_READY", Send("PATCH", item, admin_token_, "{\"value\":1}"));
  Expect(503, "NOT_READY", Send("DELETE", item, admin_token_));
  Expect(503, "NOT_READY",
         Send("PUT", access, admin_token_, Access("admin", "active")));
  Expect(503, "NOT_READY", Send("GET", "/v1/ready"));
  EXPECT_EQ(service_->system().store.Serialize(), before);
  EXPECT_EQ(Send("GET", "/v1/me", member_token_).body, member_);

  fs::rename(moved, dir_);
  Expect(200, "", Send("GET", "/v1/ready"));
  Expect(201, "", Send("POST", "/v1/accounts", "", Credentials("newcomer")));
  Restart();
  Login("newcomer");
}

TEST_F(ApiTest, DamagedFileIsNotOverwritten) {
  ASSERT_TRUE(WriteWholeFile(DataPath(), "not a data file"));
  service_ = std::make_unique<api::ApiService>(DataPath(), kBootstrapToken);
  EXPECT_FALSE(service_->Open().ok());
  Expect(503, "NOT_READY", Send("GET", "/v1/ready"));
  Expect(503, "NOT_READY", Send("POST", "/v1/bootstrap", kBootstrapToken,
                                Credentials("root_admin")));
  std::string content;
  ASSERT_TRUE(ReadWholeFile(DataPath(), &content));
  EXPECT_EQ(content, "not a data file");
}

// 前序实验保存的数据文件没有票价、账号状态和初始化标记，仍应能读取。
TEST(DataFileTest, ReadsFilesFromEarlierLabs) {
  const std::string old_text =
      "TICKETING-DATA 1\n"
      "META\t9\t1\t0\n"
      "USER\t1\torg\t文艺部\t00\t2\n"
      "ACT\t2\t1\t音乐会\t\t演出\t2\t\t\t1\t0\n"
      "SES\t3\t2\t草坪\t100\t200\t10\t90\t80\t0\t0\n"
      "TT\t4\t3\t普通票\t50\t0\n";
  Store store;
  ASSERT_TRUE(store.Parse(old_text).ok());
  EXPECT_EQ(store.data().initial_admin, 0);
  EXPECT_EQ(store.FindUser(1)->status, AccountStatus::kActive);
  EXPECT_EQ(store.FindTicketType(4)->price, 0);
  // 取值越界的新字段视为损坏。
  EXPECT_FALSE(store.Parse(old_text + "TT\t5\t3\tVIP\t50\t0\t-1\n").ok());
  EXPECT_FALSE(store.Parse(old_text + "USER\t5\ta\tb\t00\t1\t2\n").ok());
}

// 接口新增的票种就是业务层里的票种，可以正常报名；删除时已有报名会退掉。
TEST_F(ApiTest, ItemsAreRealTicketTypes) {
  Prepare();
  const std::string id = AddItem(990);
  System& system = service_->system();
  const TicketType* type = system.activities.ActiveTicketTypes().front();
  EXPECT_EQ("T" + std::to_string(type->id), id);
  EXPECT_EQ(type->name, "票种 1");
  EXPECT_EQ(type->price, 990);
  EXPECT_EQ(type->capacity, 100);

  const Actor member{system.store.FindUserByAccount("member")->id,
                     Role::kParticipant};
  RegisterResult result;
  ASSERT_TRUE(system.registrations
                  .Register(member, type->session_id, type->id, &result).ok());
  // 改价不影响名称、名额和已有报名。
  Send("PATCH", "/v1/item?id=" + id, admin_token_, "{\"value\":1200}");
  type = system.activities.ActiveTicketTypes().front();
  EXPECT_EQ(type->name, "票种 1");
  EXPECT_EQ(type->price, 1200);
  EXPECT_EQ(system.registrations.Occupied(type->id), 1);

  Send("DELETE", "/v1/item?id=" + id, admin_token_);
  EXPECT_EQ(system.store.FindRegistration(result.registration_id)->status,
            RegStatus::kCancelled);
  EXPECT_FALSE(system.store.data().messages.empty());
}

// 默认场次被取消后，新增票种会重新准备一个场次。
TEST_F(ApiTest, RecreatesDefaultSession) {
  Prepare();
  const std::string first = AddItem(990);
  System& system = service_->system();
  const Actor admin{system.store.data().initial_admin, Role::kAdmin};
  CancelImpact impact;
  ASSERT_TRUE(system.activities
                  .CancelSession(admin, system.store.data().default_session,
                                 "场地停用", &impact).ok());
  Expect(404, "NOT_FOUND", Send("GET", "/v1/item?id=" + first, admin_token_));
  const std::string second = AddItem(500);
  EXPECT_EQ(Send("GET", "/v1/item", admin_token_).body,
            "{\"items\":[{\"id\":\"" + second + "\",\"value\":500}]}");
}

// 以下用例启动真实的服务器。
class ServerTest : public ApiTest {
 protected:
  static constexpr int kPort = 48300;

  void SetUp() override {
    ApiTest::SetUp();
    Prepare();
    thread_ = std::thread([this] {
      http::HttpServer server([this](const http::Request& request) {
        return service_->Handle(request);
      });
      const Status served = server.Serve(kPort, [] {}, &stop_);
      EXPECT_TRUE(served.ok()) << served.message();
    });
    // 等服务器开始监听。
    for (int i = 0; i < 100 && !Connect().valid(); ++i) {
      std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
  }
  void TearDown() override {
    stop_ = true;
    thread_.join();
    ApiTest::TearDown();
  }

  static net::Socket Connect() {
    std::string error;
    return net::Socket::Connect("127.0.0.1", kPort, 3000, &error);
  }
  // 一直读到服务器关闭连接。
  static std::string ReadAll(net::Socket* socket) {
    std::string all, part;
    while (socket->ReceiveSome(4096, &part) == net::IoResult::kOk) all += part;
    return all;
  }
  static std::string Exchange(const std::string& text) {
    net::Socket socket = Connect();
    socket.SendAll(text);
    return ReadAll(&socket);
  }
  static std::string RegisterText(const std::string& username) {
    const std::string body = Credentials(username);
    return "POST /v1/accounts HTTP/1.1\r\nHost: x\r\n"
           "Content-Type: application/json\r\nContent-Length: " +
           std::to_string(body.size()) + "\r\n\r\n" + body;
  }

  std::atomic<bool> stop_{false};
  std::thread thread_;
};

TEST_F(ServerTest, AnswersAndClosesConnection) {
  const std::string reply =
      Exchange("GET /v1/ready HTTP/1.1\r\nHost: x\r\n\r\n");
  EXPECT_EQ(reply.compare(0, 17, "HTTP/1.1 200 OK\r\n"), 0) << reply;
  EXPECT_NE(reply.find("\r\nConnection: close\r\n"), std::string::npos);
  EXPECT_NE(reply.find("\"initialized\":true}"), std::string::npos);
  EXPECT_EQ(Exchange("BAD\r\n\r\n").compare(0, 12, "HTTP/1.1 400"), 0);
}

TEST_F(ServerTest, SendsContinueBeforeBody) {
  const std::string text = RegisterText("continue_user");
  const size_t split = text.find("\r\n\r\n") + 4;
  net::Socket socket = Connect();
  std::string head = text.substr(0, split);
  head.insert(head.find("\r\n") + 2, "Expect: 100-continue\r\n");
  socket.SendAll(head);
  std::string line;
  ASSERT_TRUE(socket.ReceiveLine(&line, 100));
  EXPECT_EQ(line, "HTTP/1.1 100 Continue\r");
  socket.SendAll(text.substr(split));
  EXPECT_NE(ReadAll(&socket).find("HTTP/1.1 201 Created"), std::string::npos);
}

TEST_F(ServerTest, RejectsHugeBodyWithoutReset) {
  const std::string body(http::RequestParser::kMaxBody * 4, ' ');
  const std::string reply = Exchange(
      "POST /v1/auth/login HTTP/1.1\r\nContent-Type: application/json\r\n"
      "Content-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body);
  EXPECT_EQ(reply.compare(0, 12, "HTTP/1.1 413"), 0) << reply;
}

TEST_F(ServerTest, SlowClientsDoNotBlockOthers) {
  std::vector<net::Socket> idle;
  for (int i = 0; i < 100; ++i) {
    idle.push_back(Connect());
    if (i % 2 == 0) idle.back().SendAll("GET /v1/ready HT");
  }
  EXPECT_EQ(Exchange("GET /v1/ready HTTP/1.1\r\n\r\n").compare(0, 12,
                                                              "HTTP/1.1 200"),
            0);
}

TEST_F(ServerTest, ConcurrentRegistrationHasOneWinner) {
  for (int round = 0; round < 10; ++round) {
    const std::string text = RegisterText("rival" + std::to_string(round));
    std::atomic<int> created{0}, taken{0};
    std::vector<std::thread> threads;
    for (int i = 0; i < 8; ++i) {
      threads.emplace_back([&] {
        const std::string reply = Exchange(text);
        if (reply.find("HTTP/1.1 201") == 0) ++created;
        if (reply.find("USERNAME_TAKEN") != std::string::npos) ++taken;
      });
    }
    for (std::thread& thread : threads) thread.join();
    EXPECT_EQ(created, 1);
    EXPECT_EQ(taken, 7);
  }
}

}  // namespace
}  // namespace ticketing
