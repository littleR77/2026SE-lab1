// Copyright 2026 R
// 实验五：JSON 解析、数字换算和 HTTP 报文解析的单元测试。
#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "common/json.h"
#include "common/text_util.h"
#include "http/message.h"
#include "http/request_parser.h"

namespace ticketing {
namespace {

using http::RequestParser;
using State = http::RequestParser::State;

JsonResult Parse(const std::string& text) {
  std::vector<JsonMember> members;
  return ParseJsonObject(text, &members);
}

// 解析 {"v": <literal>} 并返回其中的字符串。
std::string StringOf(const std::string& literal) {
  std::vector<JsonMember> members;
  EXPECT_EQ(ParseJsonObject("{\"v\":" + literal + "}", &members),
            JsonResult::kOk)
      << literal;
  return members.empty() ? "" : members[0].text;
}

std::string Repeat(const std::string& text, int count) {
  std::string out;
  for (int i = 0; i < count; ++i) out += text;
  return out;
}

TEST(TextTest, CountsUnicodeScalars) {
  EXPECT_EQ(CountScalars(""), 0);
  EXPECT_EQ(CountScalars("abc"), 3);
  EXPECT_EQ(CountScalars("票价"), 2);
  EXPECT_EQ(CountScalars("🚀"), 1);
  EXPECT_EQ(CountScalars(std::string("a\0b", 3)), 3);
}

TEST(TextTest, RejectsInvalidUtf8) {
  for (const char* text : {
           "\x80", "\xC3", "\xE7\xA5", "\xF0\x9F\x9A",  // 不完整
           "\xC0\x80", "\xE0\x80\x80", "\xF0\x80\x80\x80",  // 过长编码
           "\xED\xA0\x80", "\xED\xBF\xBF",                  // 代理码点
           "\xF4\x90\x80\x80", "\xF8\x88\x80\x80\x80", "\xFF"}) {
    EXPECT_EQ(CountScalars(text), -1);
  }
}

TEST(JsonTest, KeepsTopLevelMembers) {
  std::vector<JsonMember> members;
  ASSERT_EQ(ParseJsonObject(" {\"a\" : \"x\", \"b\":-1.5e3,\n\"c\":null,"
                            "\"d\":true,\"e\":[1,{\"a\":2}],\"f\":{}}\t",
                            &members),
            JsonResult::kOk);
  ASSERT_EQ(members.size(), 6u);
  EXPECT_EQ(members[0].name, "a");
  EXPECT_EQ(members[0].type, JsonType::kString);
  EXPECT_EQ(members[0].text, "x");
  EXPECT_EQ(members[1].type, JsonType::kNumber);
  EXPECT_EQ(members[1].text, "-1.5e3");
  EXPECT_EQ(members[2].type, JsonType::kNull);
  EXPECT_EQ(members[3].type, JsonType::kBool);
  EXPECT_EQ(members[4].type, JsonType::kArray);
  EXPECT_EQ(members[5].name, "f");
  EXPECT_EQ(members[5].type, JsonType::kObject);
}

TEST(JsonTest, DecodesEscapes) {
  EXPECT_EQ(StringOf("\"\\\"\\\\\\/\\b\\f\\n\\r\\t\""), "\"\\/\b\f\n\r\t");
  EXPECT_EQ(StringOf("\"\\u0041\\u7968\""), "A票");
  EXPECT_EQ(StringOf("\"\\ud83d\\ude80\""), "🚀");
  EXPECT_EQ(StringOf("\"\\uD83D\\uDE80🚀\""), "🚀🚀");
  // 单独的代理在语法上合法，但不是有效文本。
  EXPECT_EQ(CountScalars(StringOf("\"\\ud800\"")), -1);
  EXPECT_EQ(CountScalars(StringOf("\"\\udc00\\ud800\"")), -1);
  EXPECT_EQ(CountScalars(StringOf("\"\\ud800\\u0041\"")), -1);
}

TEST(JsonTest, RejectsMalformedText) {
  for (const char* text :
       {"", " ", "{", "}", "{\"a\"}", "{\"a\":}", "{\"a\":1,}", "{,}",
        "{\"a\" 1}", "{a:1}", "{'a':1}", "{\"a\":1 \"b\":2}", "{\"a\":1}}",
        "{\"a\":1} x", "{} {}", "[1,]", "[1 2]", "[", "]", "{\"a\":[}",
        "{\"a\":[1}]", "{\"a\":01}", "{\"a\":1.}", "{\"a\":.5}", "{\"a\":+1}",
        "{\"a\":-}", "{\"a\":1e}", "{\"a\":1e+}", "{\"a\":0x10}",
        "{\"a\":NaN}", "{\"a\":Infinity}", "{\"a\":-Infinity}",
        "{\"a\":tru}", "{\"a\":True}", "{\"a\":nul}", "{\"a\":\"x}",
        "{\"a\":\"\\x\"}", "{\"a\":\"\\u12g4\"}", "{\"a\":\"\\u12\"}",
        "{\"a\":\"\\", "{\"a\":\"\t\"}", "{\"a\":\"\n\"}", "// x\n{}",
        "{\"a\":1/**/}", "\xEF\xBB\xBF{}", "{\"a\":\"\xFF\"}",
        "{\"a\":\"\xED\xA0\x80\"}"}) {
    EXPECT_EQ(Parse(text), JsonResult::kMalformed) << text;
  }
  EXPECT_EQ(Parse(std::string("{}\0", 3)), JsonResult::kMalformed);
}

TEST(JsonTest, RejectsDuplicateNames) {
  EXPECT_EQ(Parse("{\"a\":1,\"a\":1}"), JsonResult::kMalformed);
  // 比较的是解码后的字段名，嵌套的对象也要检查。
  EXPECT_EQ(Parse("{\"value\":1,\"\\u0076alue\":2}"), JsonResult::kMalformed);
  EXPECT_EQ(Parse("{\"a\":{\"b\":1,\"b\":2}}"), JsonResult::kMalformed);
  EXPECT_EQ(Parse("[{\"b\":1,\"b\":2}]"), JsonResult::kMalformed);
  // 不同对象里的同名字段不算重复。
  EXPECT_EQ(Parse("{\"a\":{\"a\":1},\"b\":{\"a\":1}}"), JsonResult::kOk);
}

TEST(JsonTest, ReportsNonObjects) {
  for (const char* text : {"[]", "[{}]", "1", "\"a\"", "null", "true"}) {
    EXPECT_EQ(Parse(text), JsonResult::kNotObject) << text;
  }
}

TEST(JsonTest, DeepNestingDoesNotOverflowStack) {
  const int depth = 100000;
  EXPECT_EQ(Parse(Repeat("[", depth) + Repeat("]", depth)),
            JsonResult::kNotObject);
  EXPECT_EQ(Parse(Repeat("{\"a\":", depth) + "1" + Repeat("}", depth)),
            JsonResult::kOk);
  EXPECT_EQ(Parse(Repeat("[", depth)), JsonResult::kMalformed);
}

TEST(JsonTest, ConvertsIntegersExactly) {
  const struct {
    const char* text;
    int64_t value;  // -1 表示应当拒绝
  } kCases[] = {
      {"0", 0}, {"-0", 0}, {"0.0", 0}, {"-0.0e5", 0}, {"0e999999999999", 0},
      {"990", 990}, {"990.0", 990}, {"990.000", 990}, {"9.9e2", 990},
      {"9.9E+2", 990}, {"99000e-2", 990}, {"0.99e3", 990}, {"1e6", 1000000},
      {"1000000", 1000000}, {"1000000.0", 1000000},
      {"1000001", -1}, {"1000000.1", -1}, {"9.9", -1}, {"-1", -1},
      {"-0.1", -1}, {"0.5", -1}, {"990.0000000000000000001", -1},
      {"1e7", -1}, {"1e400", -1}, {"1e-400", -1}, {"1e-1", -1},
      {"1e99999999999999999999", -1}, {"1e-99999999999999999999", -1},
      {"123456789012345678901234567890", -1},
  };
  for (const auto& c : kCases) {
    int64_t value = -1;
    const bool ok = JsonNumberToInt(c.text, 0, 1000000, &value);
    EXPECT_EQ(ok, c.value >= 0) << c.text;
    EXPECT_EQ(value, c.value) << c.text;
  }
}

TEST(JsonTest, QuotesText) {
  EXPECT_EQ(JsonQuote("票\"\\\n\x7F"), "\"票\\\"\\\\\\u000a\\u007f\"");
  EXPECT_EQ(StringOf(JsonQuote("票\"\\\n\x7F")), "票\"\\\n\x7F");
}

// 一次送入全部数据，再逐字节送入一遍，两次结果必须一致。
RequestParser ParseHttp(const std::string& text, State expected) {
  RequestParser whole, split;
  EXPECT_EQ(whole.Feed(text), expected) << text.substr(0, 200);
  State state = State::kReading;
  for (const char c : text) {
    state = split.Feed(std::string(1, c));
    if (state != State::kReading) break;
  }
  EXPECT_EQ(state, expected) << text.substr(0, 200);
  EXPECT_EQ(whole.error_status(), split.error_status());
  EXPECT_EQ(whole.request().path, split.request().path);
  EXPECT_EQ(whole.request().body, split.request().body);
  return whole;
}

int ErrorOf(const std::string& text) {
  return ParseHttp(text, State::kError).error_status();
}

TEST(HttpParserTest, ParsesRequestWithoutBody) {
  const http::Request r =
      ParseHttp("GET /v1/item?id=T7 HTTP/1.1\r\nHost: x\r\n"
                "Authorization:  Bearer abc \r\n\r\n",
                State::kDone)
          .request();
  EXPECT_EQ(r.method, "GET");
  EXPECT_EQ(r.path, "/v1/item");
  EXPECT_EQ(r.query, "id=T7");
  EXPECT_EQ(r.body, "");
  std::string value;
  EXPECT_TRUE(r.Header("authorization", &value));
  EXPECT_EQ(value, "Bearer abc");
  EXPECT_FALSE(r.Header("content-type", &value));
}

TEST(HttpParserTest, ReadsBodies) {
  EXPECT_EQ(ParseHttp("POST / HTTP/1.1\r\nContent-Length: 5\r\n\r\nhello",
                      State::kDone).request().body, "hello");
  EXPECT_EQ(ParseHttp("POST / HTTP/1.1\r\ncontent-length: 5\r\n"
                      "Content-Length: 5\r\n\r\nhello",
                      State::kDone).request().body, "hello");
  EXPECT_EQ(ParseHttp("POST / HTTP/1.1\r\nTransfer-Encoding: Chunked\r\n\r\n"
                      "3\r\nhel\r\n2;note=1\r\nlo\r\n0\r\nX-Sum: 1\r\n\r\n",
                      State::kDone).request().body, "hello");
  // 只用换行符分隔，以及请求行前面有空行，也能识别。
  EXPECT_EQ(ParseHttp("\r\n\nPOST / HTTP/1.0\nContent-Length: 2\n\nok",
                      State::kDone).request().body, "ok");
  ParseHttp("POST / HTTP/1.1\r\nContent-Length: 5\r\n\r\nhell",
            State::kReading);
}

TEST(HttpParserTest, HandlesRequestTargets) {
  const struct {
    const char* target;
    const char* path;
    const char* query;
  } kCases[] = {
      {"/a?b?c=d", "/a", "b?c=d"},
      {"/a?", "/a", ""},
      {"http://host:8080/v1/ready?x=1", "/v1/ready", "x=1"},
      {"http://host", "/", ""},
      {"http://host?x=1", "/", "x=1"},
      {"*", "*", ""},
  };
  for (const auto& c : kCases) {
    const http::Request r =
        ParseHttp("GET " + std::string(c.target) + " HTTP/1.1\r\n\r\n",
                  State::kDone).request();
    EXPECT_EQ(r.path, c.path) << c.target;
    EXPECT_EQ(r.query, c.query) << c.target;
  }
}

TEST(HttpParserTest, RejectsBadMessages) {
  EXPECT_EQ(ErrorOf("GET /\r\n\r\n"), 400);
  EXPECT_EQ(ErrorOf("GET  / HTTP/1.1\r\n\r\n"), 400);
  EXPECT_EQ(ErrorOf("G(T / HTTP/1.1\r\n\r\n"), 400);
  EXPECT_EQ(ErrorOf("GET /\x01 HTTP/1.1\r\n\r\n"), 400);
  EXPECT_EQ(ErrorOf("GET / HTTP/2.0\r\n\r\n"), 505);
  EXPECT_EQ(ErrorOf("GET / FTP/1.1\r\n\r\n"), 400);
  EXPECT_EQ(ErrorOf("GET / HTTP/1.1\r\nNoColon\r\n\r\n"), 400);
  EXPECT_EQ(ErrorOf("GET / HTTP/1.1\r\nName : x\r\n\r\n"), 400);
  EXPECT_EQ(ErrorOf("GET / HTTP/1.1\r\nA: x\r\n folded\r\n\r\n"), 400);
  EXPECT_EQ(ErrorOf("GET / HTTP/1.1\r\nA: x\x01y\r\n\r\n"), 400);
  const std::string post = "POST / HTTP/1.1\r\n";
  EXPECT_EQ(ErrorOf(post + "Content-Length: -1\r\n\r\n"), 400);
  EXPECT_EQ(ErrorOf(post + "Content-Length: 1x\r\n\r\n"), 400);
  EXPECT_EQ(ErrorOf(post + "Content-Length:\r\n\r\n"), 400);
  EXPECT_EQ(ErrorOf(post + "Content-Length: 1\r\nContent-Length: 2\r\n\r\n"),
            400);
  EXPECT_EQ(ErrorOf(post + "Content-Length: 1\r\n"
                           "Transfer-Encoding: chunked\r\n\r\n"), 400);
  EXPECT_EQ(ErrorOf(post + "Transfer-Encoding: gzip\r\n\r\n"), 501);
  EXPECT_EQ(ErrorOf(post + "Transfer-Encoding: chunked\r\n\r\nxyz\r\n"), 400);
  EXPECT_EQ(ErrorOf(post + "Transfer-Encoding: chunked\r\n\r\n1\r\nabc\r\n"),
            400);
}

TEST(HttpParserTest, LimitsSizes) {
  EXPECT_EQ(ErrorOf("GET /" + std::string(9000, 'a') + " HTTP/1.1\r\n\r\n"),
            414);
  EXPECT_EQ(ErrorOf("GET / HTTP/1.1\r\nA: " + std::string(17000, 'a') +
                    "\r\n\r\n"), 431);
  EXPECT_EQ(ErrorOf("GET / HTTP/1.1\r\n" +
                    Repeat("A: 0123456789\r\n", 2000) + "\r\n"), 431);
  // 正文过大不算报文错误：先完成认证，再由接口返回 413。
  const std::string post = "POST / HTTP/1.1\r\n";
  const std::string over = std::to_string(RequestParser::kMaxBody + 1);
  for (const std::string& text :
       {post + "Content-Length: " + over + "\r\n\r\n",
        post + "Content-Length: 99999999999999999999\r\n\r\n",
        post + "Transfer-Encoding: chunked\r\n\r\nfffffff\r\n",
        post + "Transfer-Encoding: chunked\r\n\r\nffffffffffffffffff\r\n"}) {
    EXPECT_TRUE(ParseHttp(text, State::kDone).request().body_too_large);
  }
}

TEST(HttpParserTest, AsksForContinueOnce) {
  RequestParser parser;
  EXPECT_EQ(parser.Feed("POST / HTTP/1.1\r\nExpect: 100-Continue\r\n"
                        "Content-Length: 2\r\n\r\n"), State::kReading);
  EXPECT_TRUE(parser.TakeContinue());
  EXPECT_FALSE(parser.TakeContinue());
  EXPECT_EQ(parser.Feed("ok"), State::kDone);
  EXPECT_FALSE(parser.TakeContinue());
}

TEST(HttpMessageTest, ParsesQueries) {
  http::Fields fields;
  ASSERT_TRUE(http::ParseQuery("id=T7&&x=a%20b+c&%69d&y=", &fields));
  const http::Fields expected = {
      {"id", "T7"}, {"x", "a b c"}, {"id", ""}, {"y", ""}};
  EXPECT_EQ(fields, expected);
  EXPECT_FALSE(http::ParseQuery("id=%", &fields));
  EXPECT_FALSE(http::ParseQuery("id=%4", &fields));
  EXPECT_FALSE(http::ParseQuery("id=%zz", &fields));
}

TEST(HttpMessageTest, SerializesResponses) {
  http::Response response;
  response.status = 201;
  response.body = "{\"message\":\"票\"}";  // 汉字占 3 个字节
  const std::string text = response.Serialize(true);
  EXPECT_EQ(text.compare(0, 22, "HTTP/1.1 201 Created\r\n"), 0);
  EXPECT_NE(text.find("\r\nContent-Length: 17\r\n"), std::string::npos);
  EXPECT_NE(text.find("\r\nContent-Type: application/json\r\n"),
            std::string::npos);
  EXPECT_EQ(text.substr(text.size() - 17), response.body);
  // HEAD：响应头不变，没有正文。
  EXPECT_EQ(response.Serialize(false) + response.body, text);

  http::Response empty;
  empty.status = 204;
  EXPECT_EQ(empty.Serialize(true).find("Content-"), std::string::npos);
}

}  // namespace
}  // namespace ticketing
