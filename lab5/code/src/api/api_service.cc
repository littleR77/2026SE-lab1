// Copyright 2026 R
#include "api/api_service.h"

#include <algorithm>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "common/file_util.h"
#include "common/text_util.h"
#include "common/time_util.h"

namespace ticketing {
namespace api {
namespace {

// 新增票种时，请求里只有票价，其余业务数据使用这里的默认值。
// 默认场次放在很久以后，一直处于报名阶段，不会因为时间流逝而结束。
constexpr char kDefaultTitle[] = "平台自营活动";
constexpr char kDefaultCategory[] = "其他";
constexpr char kDefaultLocation[] = "线上";
constexpr int kDefaultCapacity = 100;

// 删除票种时写进取消通知的原因。
constexpr char kDeleteReason[] = "管理员删除了该票种";

// 账号和票种在接口中的编号：一个字母加内部编号，例如 U1、T7。
constexpr char kAccountPrefix = 'U';
constexpr char kItemPrefix = 'T';

struct RoleEntry {
  Role role;
  const char* name;
};
// 接口支持的角色。participant 是注册后的默认角色。
constexpr RoleEntry kRoles[] = {
    {Role::kParticipant, "participant"},
    {Role::kOrganizer, "organizer"},
    {Role::kChecker, "checker"},
    {Role::kAdmin, "admin"},
};

const char* RoleToApi(Role role) {
  for (const RoleEntry& entry : kRoles) {
    if (entry.role == role) return entry.name;
  }
  return "";
}

bool RoleFromApi(const std::string& name, Role* role) {
  for (const RoleEntry& entry : kRoles) {
    if (name != entry.name) continue;
    *role = entry.role;
    return true;
  }
  return false;
}

std::string FormatId(char prefix, Id id) {
  return prefix + std::to_string(id);
}

// 编号的格式：字母或数字开头，最多 64 位字母、数字、下划线或连字符。
bool IsValidId(const std::string& text) {
  if (text.empty() || text.size() > 64) return false;
  for (size_t i = 0; i < text.size(); ++i) {
    const char c = text[i];
    const bool letter = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
    const bool digit = c >= '0' && c <= '9';
    if (!letter && !digit && (i == 0 || (c != '_' && c != '-'))) return false;
  }
  return true;
}

// 把 "T7" 还原成 7。不是本服务生成的写法时返回 0，即不存在的编号。
Id ParseId(char prefix, const std::string& text) {
  if (text.size() < 2 || text.size() > 18 || text[0] != prefix ||
      text[1] == '0' ||
      text.find_first_not_of("0123456789", 1) != std::string::npos) {
    return 0;
  }
  return std::stoll(text.substr(1));
}

http::Response Json(int status, const std::string& body) {
  http::Response response;
  response.status = status;
  response.body = body;
  return response;
}

http::Response Error(int status, const char* code, const std::string& message) {
  return Json(status, "{\"code\":" + JsonQuote(code) +
                          ",\"message\":" + JsonQuote(message) + "}");
}

http::Response Unauthenticated(const std::string& message) {
  http::Response response = Error(401, "UNAUTHENTICATED", message);
  response.headers.emplace_back("WWW-Authenticate", "Bearer");
  return response;
}

http::Response InvalidRequest(const std::string& message) {
  return Error(422, "INVALID_REQUEST", message);
}

http::Response NotReady(const std::string& message) {
  return Error(503, "NOT_READY", message);
}

// 把业务层的失败翻译成响应。conflict 是 409 时使用的错误码。
http::Response FromStatus(const Status& status, const char* conflict) {
  switch (status.code()) {
    case StatusCode::kInvalid: return InvalidRequest(status.message());
    case StatusCode::kForbidden:
      return Error(403, "FORBIDDEN", status.message());
    case StatusCode::kNotFound:
      return Error(404, "NOT_FOUND", status.message());
    case StatusCode::kUnavailable: return NotReady(status.message());
    default: return Error(409, conflict, status.message());
  }
}

// 比较两个令牌。耗时与内容无关，避免通过响应时间逐位猜测。
bool SameToken(const std::string& a, const std::string& b) {
  if (a.size() != b.size()) return false;
  unsigned char difference = 0;
  for (size_t i = 0; i < a.size(); ++i) {
    difference |= static_cast<unsigned char>(a[i] ^ b[i]);
  }
  return difference == 0;
}

// 取出 "Authorization: Bearer <令牌>" 中的令牌；没有时返回空串。
std::string BearerToken(const http::Request& request) {
  std::string value;
  if (!request.Header("authorization", &value)) return "";
  if (value.size() < 7 || ToLower(value.substr(0, 7)) != "bearer ") return "";
  const size_t start = value.find_first_not_of(' ', 7);
  return start == std::string::npos ? "" : value.substr(start);
}

// Content-Type 是否为 UTF-8 编码的 application/json。
bool IsJsonMedia(const http::Request& request) {
  std::string value;
  if (!request.Header("content-type", &value)) return false;
  // 去掉空白和引号后按分号拆开，例如 application/json;charset=utf-8。
  std::string text;
  for (const char c : ToLower(value)) {
    if (c != ' ' && c != '\t' && c != '"') text += c;
  }
  size_t end = std::min(text.find(';'), text.size());
  if (text.substr(0, end) != "application/json") return false;
  while (end < text.size()) {
    const size_t start = end + 1;
    end = std::min(text.find(';', start), text.size());
    const std::string parameter = text.substr(start, end - start);
    if (parameter.compare(0, 8, "charset=") == 0 &&
        parameter != "charset=utf-8") {
      return false;
    }
  }
  return true;
}

// 读取 JSON 对象正文。失败时写好错误响应并返回 false。
bool ReadBody(const http::Request& request, std::vector<JsonMember>* members,
              http::Response* error) {
  if (request.body_too_large) {
    *error = Error(413, "PAYLOAD_TOO_LARGE", "请求正文过大");
    return false;
  }
  if (!IsJsonMedia(request)) {
    *error = Error(415, "UNSUPPORTED_MEDIA_TYPE",
                   "请求正文须为 UTF-8 编码的 application/json");
    return false;
  }
  switch (ParseJsonObject(request.body, members)) {
    case JsonResult::kOk: return true;
    case JsonResult::kMalformed:
      *error = Error(400, "INVALID_JSON",
                     "请求正文不是合法的 JSON，或包含重复字段");
      return false;
    case JsonResult::kNotObject: break;
  }
  *error = InvalidRequest("请求正文须为 JSON 对象");
  return false;
}

// 读取账号类接口的正文：全部是字符串字段。
// required 必须出现，optional 可以省略，出现其他字段时报错。
bool ReadStrings(const http::Request& request,
                 const std::vector<std::string>& required,
                 const std::vector<std::string>& optional,
                 std::map<std::string, std::string>* values,
                 http::Response* error) {
  std::vector<JsonMember> members;
  if (!ReadBody(request, &members, error)) return false;
  auto has = [](const std::vector<std::string>& names,
                const std::string& name) {
    return std::find(names.begin(), names.end(), name) != names.end();
  };
  for (const JsonMember& member : members) {
    if (!has(required, member.name) && !has(optional, member.name)) {
      *error = InvalidRequest("不接受的字段，本接口只接受约定的字段");
      return false;
    }
    if (member.type != JsonType::kString) {
      *error = InvalidRequest("字段 " + member.name + " 须为字符串");
      return false;
    }
    (*values)[member.name] = member.text;
  }
  for (const std::string& name : required) {
    if (values->count(name) == 0) {
      *error = InvalidRequest("缺少字段 " + name);
      return false;
    }
  }
  return true;
}

// 读取用户名和密码，并检查格式。用于初始化、注册和登录。
bool ReadCredentials(const http::Request& request,
                     const std::vector<std::string>& optional,
                     std::map<std::string, std::string>* values,
                     http::Response* error) {
  if (!ReadStrings(request, {"username", "password"}, optional, values,
                   error)) {
    return false;
  }
  if (!AccountService::IsValidUsername((*values)["username"])) {
    *error = InvalidRequest(
        "用户名须为 3～32 位小写字母、数字或 _ . -，并以小写字母开头");
    return false;
  }
  if (!AccountService::IsValidPassword((*values)["password"])) {
    *error = InvalidRequest("密码须为 8～128 个字符");
    return false;
  }
  return true;
}

// 读取业务记录的正文，只接受 value（票价，单位为分）。
bool ReadPrice(const http::Request& request, int* price,
               http::Response* error) {
  std::vector<JsonMember> members;
  if (!ReadBody(request, &members, error)) return false;
  // 先检查字段是否存在，再检查取值：0 是有效的票价，不能当作没有填写。
  const JsonMember* value = nullptr;
  for (const JsonMember& member : members) {
    if (member.name != "value") {
      *error = InvalidRequest("不接受的字段，本接口只接受 value");
      return false;
    }
    value = &member;
  }
  if (value == nullptr) {
    *error = InvalidRequest("缺少字段 value");
    return false;
  }
  int64_t number = 0;
  if (value->type != JsonType::kNumber ||
      !JsonNumberToInt(value->text, 0, kMaxTicketPrice, &number)) {
    *error = InvalidRequest("value 须为 0～1000000 的整数，单位为分");
    return false;
  }
  *price = static_cast<int>(number);
  return true;
}

// 读取查询参数中的票种编号。只接受 id，未知或重复的参数都报错。
// 没有提供 id 时 *id 为空串。
bool ReadItemId(const http::Request& request, bool required, std::string* id,
                http::Response* error) {
  http::Fields fields;
  if (!http::ParseQuery(request.query, &fields)) {
    *error = InvalidRequest("查询参数的编码不正确");
    return false;
  }
  if (fields.size() > 1 || (fields.size() == 1 && fields[0].first != "id")) {
    *error = InvalidRequest("查询参数重复或不受支持，本接口只接受一个 id");
    return false;
  }
  if (fields.empty()) {
    id->clear();
    if (!required) return true;
    *error = InvalidRequest("缺少查询参数 id");
    return false;
  }
  *id = fields[0].second;
  if (IsValidId(*id)) return true;
  *error = InvalidRequest("id 的格式不正确");
  return false;
}

std::string ItemJson(const TicketType& type) {
  return "{\"id\":" + JsonQuote(FormatId(kItemPrefix, type.id)) +
         ",\"value\":" + std::to_string(type.price) + "}";
}

http::Response ItemNotFound() {
  return Error(404, "NOT_FOUND", "票种不存在或已删除");
}

// 路径与模板是否一致。模板中的 "{id}" 匹配任意一段，内容写入 *id。
bool MatchPath(const std::string& pattern, const std::string& path,
               std::string* id) {
  size_t i = 0, j = 0;
  while (i < pattern.size() && j < path.size()) {
    // 两边各取一段（开头的斜杠也算进来）。
    const size_t i_end = std::min(pattern.find('/', i + 1), pattern.size());
    const size_t j_end = std::min(path.find('/', j + 1), path.size());
    const std::string expected = pattern.substr(i, i_end - i);
    std::string actual;
    if (!http::PercentDecode(path.substr(j, j_end - j), false, &actual)) {
      return false;
    }
    if (expected == "/{id}") {
      *id = actual.substr(1);
    } else if (expected != actual) {
      return false;
    }
    i = i_end;
    j = j_end;
  }
  return i == pattern.size() && j == path.size();
}

}  // namespace

Status ApiService::Open() {
  if (FileExists(path_)) {
    const Status loaded = system_.store.Load(path_);
    if (!loaded.ok()) return loaded;
  }
  // 马上写一次，确认数据目录可写。
  const Status saved = system_.store.Save(path_);
  if (!saved.ok()) return saved;
  opened_ = true;
  storage_ok_ = true;
  return Status::Ok();
}

Status ApiService::Write(const std::function<Status()>& action) {
  Transaction tx(&system_.store);
  system_.store.ClearDirty();
  const Status result = action();
  if (!result.ok()) return result;
  if (system_.store.dirty()) {
    system_.store.data().clock_now = system_.clock.Now();
    storage_ok_ = system_.store.Save(path_).ok();
    if (!storage_ok_) {
      return Status::Error(StatusCode::kUnavailable,
                           "数据暂时无法保存，请稍后再试");
    }
  }
  tx.Commit();
  system_.store.ClearDirty();
  return result;
}

void ApiService::Tick() {
  if (!opened_) return;
  system_.clock.Set(ChinaNow());
  Write([this] {
    system_.scheduler.RunDue();
    return Status::Ok();
  });
}

const std::vector<ApiService::Route>& ApiService::Routes() {
  static const std::vector<Route> kRoutes = {
      {"GET", "/v1/ready", Access::kAnyone, &ApiService::GetReady},
      {"POST", "/v1/bootstrap", Access::kAnyone, &ApiService::Bootstrap},
      {"POST", "/v1/accounts", Access::kAnyone, &ApiService::RegisterAccount},
      {"GET", "/v1/accounts", Access::kAdmin, &ApiService::ListAccounts},
      {"PUT", "/v1/accounts/{id}/access", Access::kAdmin,
       &ApiService::UpdateAccess},
      {"POST", "/v1/auth/login", Access::kAnyone, &ApiService::Login},
      {"POST", "/v1/auth/logout", Access::kUser, &ApiService::Logout},
      {"GET", "/v1/me", Access::kUser, &ApiService::GetMe},
      {"POST", "/v1/item", Access::kAdmin, &ApiService::CreateItem},
      {"GET", "/v1/item", Access::kUser, &ApiService::ReadItems},
      {"PATCH", "/v1/item", Access::kAdmin, &ApiService::UpdateItem},
      {"DELETE", "/v1/item", Access::kAdmin, &ApiService::DeleteItem},
  };
  return kRoutes;
}

http::Response ApiService::Handle(const http::Request& request) {
  // HEAD 与 GET 的处理相同，由服务器省去正文。
  const std::string method =
      request.method == "HEAD" ? "GET" : request.method;
  Call call{request, "", Actor(), ""};
  std::string allowed;
  for (const Route& route : Routes()) {
    if (!MatchPath(route.path, request.path, &call.id)) continue;
    if (method != route.method) {
      allowed += (allowed.empty() ? "" : ", ") + std::string(route.method);
      continue;
    }
    system_.clock.Set(ChinaNow());
    if (!opened_ && !Open().ok()) return NotReady("数据文件暂时无法使用");
    // 先认证，再检查权限，最后才由各接口检查参数和正文。
    if (route.access != Access::kAnyone) {
      if (!Authenticate(&call)) {
        return Unauthenticated("请先登录，或登录令牌已失效");
      }
      if (route.access == Access::kAdmin && call.actor.role != Role::kAdmin) {
        return Error(403, "FORBIDDEN", "只有管理员可以执行该操作");
      }
    }
    return (this->*route.handler)(call);
  }
  if (allowed.empty()) return Error(404, "NOT_FOUND", "接口不存在");
  http::Response response =
      Error(405, "METHOD_NOT_ALLOWED", "该接口不支持这个请求方法");
  response.headers.emplace_back("Allow", allowed);
  return response;
}

bool ApiService::Authenticate(Call* call) const {
  call->token = BearerToken(call->request);
  const User* user = system_.accounts.FindUser(sessions_.Find(call->token));
  if (user == nullptr || user->status != AccountStatus::kActive) return false;
  call->actor = Actor{user->id, user->role};
  return true;
}

std::string ApiService::AccountJson(Id user_id) const {
  const User* user = system_.accounts.FindUser(user_id);
  const bool active = user->status == AccountStatus::kActive;
  return "{\"id\":" + JsonQuote(FormatId(kAccountPrefix, user->id)) +
         ",\"username\":" + JsonQuote(user->account) +
         ",\"displayName\":" + JsonQuote(user->display_name) +
         ",\"role\":" + JsonQuote(RoleToApi(user->role)) +
         ",\"status\":" + JsonQuote(active ? "active" : "disabled") + "}";
}

http::Response ApiService::GetReady(const Call&) {
  // 上一次写磁盘失败时再试一次，仍然失败就报告未就绪。
  if (!storage_ok_) storage_ok_ = system_.store.Save(path_).ok();
  if (!storage_ok_) return NotReady("数据目录暂时无法写入");
  return Json(200,
              std::string("{\"ready\":true,\"contract\":\"common-v1\","
                          "\"project\":\"events\",\"initialized\":") +
                  (system_.accounts.initialized() ? "true}" : "false}"));
}

http::Response ApiService::Bootstrap(const Call& call) {
  if (bootstrap_token_.empty() ||
      !SameToken(BearerToken(call.request), bootstrap_token_)) {
    return Unauthenticated("缺少初始化令牌，或初始化令牌不正确");
  }
  std::map<std::string, std::string> body;
  http::Response error;
  if (!ReadCredentials(call.request, {}, &body, &error)) return error;
  Id id = 0;
  const Status status = Write([&] {
    return system_.accounts.Bootstrap(body["username"], body["password"], &id);
  });
  if (!status.ok()) return FromStatus(status, "ALREADY_INITIALIZED");
  return Json(201, AccountJson(id));
}

http::Response ApiService::RegisterAccount(const Call& call) {
  std::map<std::string, std::string> body;
  http::Response error;
  if (!ReadCredentials(call.request, {"displayName"}, &body, &error)) {
    return error;
  }
  if (!system_.accounts.initialized()) {
    return Error(409, "NOT_INITIALIZED", "平台尚未初始化，暂时不能注册");
  }
  // 省略显示名时使用用户名；写成空串则按不合规处理。
  body.emplace("displayName", body["username"]);
  Id id = 0;
  const Status status = Write([&] {
    return system_.accounts.Register(body["username"], body["displayName"],
                                     body["password"], Role::kParticipant,
                                     &id);
  });
  if (!status.ok()) return FromStatus(status, "USERNAME_TAKEN");
  return Json(201, AccountJson(id));
}

http::Response ApiService::ListAccounts(const Call&) {
  // 编号按文本排序，例如 U1、U10、U2。
  std::map<std::string, Id> accounts;
  for (const User& user : system_.store.data().users) {
    accounts[FormatId(kAccountPrefix, user.id)] = user.id;
  }
  std::string items;
  for (const auto& account : accounts) {
    if (!items.empty()) items += ",";
    items += AccountJson(account.second);
  }
  return Json(200, "{\"items\":[" + items + "]}");
}

http::Response ApiService::UpdateAccess(const Call& call) {
  if (!IsValidId(call.id)) return InvalidRequest("账号编号的格式不正确");
  const Id target = ParseId(kAccountPrefix, call.id);
  // 目标受保护也属于权限不足，先于正文检查。
  if (system_.accounts.IsProtected(call.actor, target)) {
    return Error(403, "FORBIDDEN", "不能修改本人或初始管理员的权限");
  }
  std::map<std::string, std::string> body;
  http::Response error;
  if (!ReadStrings(call.request, {"role", "status"}, {}, &body, &error)) {
    return error;
  }
  Role role = Role::kGuest;
  if (!RoleFromApi(body["role"], &role)) {
    return InvalidRequest(
        "role 须为 participant、organizer、checker 或 admin");
  }
  if (body["status"] != "active" && body["status"] != "disabled") {
    return InvalidRequest("status 须为 active 或 disabled");
  }
  const AccountStatus state = body["status"] == "active"
                                  ? AccountStatus::kActive
                                  : AccountStatus::kDisabled;
  bool changed = false;
  const Status status = Write([&] {
    return system_.accounts.UpdateAccess(call.actor, target, role, state,
                                         &changed);
  });
  if (!status.ok()) return FromStatus(status, "CONFLICT");
  // 角色或状态变化后，该账号必须重新登录；没有变化时原令牌继续有效。
  if (changed) sessions_.RemoveAllOf(target);
  return Json(200, AccountJson(target));
}

http::Response ApiService::Login(const Call& call) {
  std::map<std::string, std::string> body;
  http::Response error;
  if (!ReadCredentials(call.request, {}, &body, &error)) return error;
  Actor actor;
  const Status status =
      system_.accounts.Login(body["username"], body["password"], &actor);
  if (!status.ok()) {
    http::Response response =
        Error(401, "INVALID_CREDENTIALS", status.message());
    response.headers.emplace_back("WWW-Authenticate",
                                  "CourseLogin realm=\"common-v1\"");
    return response;
  }
  return Json(200, "{\"accessToken\":" +
                       JsonQuote(sessions_.Create(actor.user_id)) +
                       ",\"tokenType\":\"Bearer\",\"user\":" +
                       AccountJson(actor.user_id) + "}");
}

http::Response ApiService::Logout(const Call& call) {
  sessions_.Remove(call.token);
  return Json(204, "");
}

http::Response ApiService::GetMe(const Call& call) {
  return Json(200, AccountJson(call.actor.user_id));
}

Status ApiService::AddDefaultTicketType(const Actor& actor, int price,
                                        Id* out_id) {
  TicketTypeDraft type;
  type.capacity = kDefaultCapacity;
  type.price = price;

  const EventSession* session =
      system_.store.FindSession(system_.store.data().default_session);
  const Activity* activity =
      session == nullptr ? nullptr
                         : system_.store.FindActivity(session->activity_id);
  if (activity != nullptr && activity->status == ActivityStatus::kPublished &&
      !session->cancelled && !session->finished) {
    // 默认场次可用：在其中增加一个票种，名称用序号区分。
    const std::vector<TicketType*> existing =
        system_.store.TicketTypesOf(session->id);
    auto taken = [&existing](const std::string& name) {
      return std::any_of(
          existing.begin(), existing.end(),
          [&name](const TicketType* other) { return other->name == name; });
    };
    size_t number = existing.size() + 1;
    while (taken("票种 " + std::to_string(number))) ++number;
    type.name = "票种 " + std::to_string(number);
    return system_.activities.AddTicketType(actor, session->id, type, out_id);
  }

  // 还没有默认场次，或者它已被取消：发布一个平台活动，并带上这个票种。
  type.name = "票种 1";
  SessionDraft draft_session;
  draft_session.location = kDefaultLocation;
  draft_session.reg_open_at = system_.clock.Now();
  draft_session.start_at = MakeTime(2099, 12, 31, 19, 0);
  draft_session.end_at = draft_session.start_at + 2 * kMinutesPerHour;
  draft_session.reg_close_at = draft_session.start_at;
  draft_session.checkin_start_at = draft_session.start_at - 30;
  draft_session.ticket_types.push_back(type);
  ActivityDraft draft;
  draft.title = kDefaultTitle;
  draft.category = kDefaultCategory;
  draft.description = "通过接口新增的票种都放在这个活动中。";
  draft.sessions.push_back(draft_session);
  Id activity_id = 0;
  const Status published =
      system_.activities.PublishDirectly(actor, draft, &activity_id);
  if (!published.ok()) return published;
  const Id session_id = system_.store.SessionsOf(activity_id).front()->id;
  system_.store.data().default_session = session_id;
  *out_id = system_.store.TicketTypesOf(session_id).front()->id;
  return published;
}

http::Response ApiService::CreateItem(const Call& call) {
  http::Fields fields;
  if (!http::ParseQuery(call.request.query, &fields) || !fields.empty()) {
    return InvalidRequest("新增票种不接受查询参数");
  }
  int price = 0;
  http::Response error;
  if (!ReadPrice(call.request, &price, &error)) return error;
  Id id = 0;
  const Status status =
      Write([&] { return AddDefaultTicketType(call.actor, price, &id); });
  if (!status.ok()) return FromStatus(status, "CONFLICT");
  return Json(201,
              "{\"id\":" + JsonQuote(FormatId(kItemPrefix, id)) + "}");
}

http::Response ApiService::ReadItems(const Call& call) {
  std::string id;
  http::Response error;
  if (!ReadItemId(call.request, false, &id, &error)) return error;
  if (!id.empty()) {
    const TicketType* type =
        system_.activities.FindActiveTicketType(ParseId(kItemPrefix, id));
    return type == nullptr ? ItemNotFound() : Json(200, ItemJson(*type));
  }
  std::string items;
  for (const TicketType* type : system_.activities.ActiveTicketTypes()) {
    if (!items.empty()) items += ",";
    items += ItemJson(*type);
  }
  return Json(200, "{\"items\":[" + items + "]}");
}

http::Response ApiService::UpdateItem(const Call& call) {
  std::string id;
  int price = 0;
  http::Response error;
  if (!ReadItemId(call.request, true, &id, &error)) return error;
  if (!ReadPrice(call.request, &price, &error)) return error;
  const Id type_id = ParseId(kItemPrefix, id);
  const Status status = Write([&] {
    return system_.activities.SetTicketPrice(call.actor, type_id, price);
  });
  if (!status.ok()) return FromStatus(status, "CONFLICT");
  return Json(200, ItemJson(*system_.store.FindTicketType(type_id)));
}

http::Response ApiService::DeleteItem(const Call& call) {
  std::string id;
  http::Response error;
  if (!ReadItemId(call.request, true, &id, &error)) return error;
  const Id type_id = ParseId(kItemPrefix, id);
  if (system_.activities.FindActiveTicketType(type_id) == nullptr) {
    return ItemNotFound();
  }
  // 复用“取消票种”：已有的报名会取消并通知本人，票种保留为历史记录，
  // 编号不会再次使用。
  CancelImpact impact;
  const Status status = Write([&] {
    return system_.activities.CancelTicketType(call.actor, type_id,
                                               kDeleteReason, &impact);
  });
  if (!status.ok()) return FromStatus(status, "CONFLICT");
  return Json(204, "");
}

}  // namespace api
}  // namespace ticketing
