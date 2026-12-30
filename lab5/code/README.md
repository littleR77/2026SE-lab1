# 活动现场 · 活动票务与报名系统（实验五：HTTP API 与 Docker）

校园活动票务系统，使用 C++17 编写。同一份业务核心有两个入口：
- **HTTP 接口服务** `ticketing_api`（本次实验）：13 个公共接口，打包成 Docker 镜像，构建和运行都不需要联网；
- **Windows 桌面客户端** `ticketing_app` 和它的服务器 `ticketing_server`（前序实验）。

## 用 Docker 运行接口服务

以下命令在 WSL 的 Ubuntu 终端中执行，当前目录为 `code/`。

```bash
# 只在本机第一次构建前执行（需要联网）：评测机的 C++ 基础镜像没有公开，
# 先用 Debian 13 加 g++ 做一个同名的替代镜像
docker build -t coursejudge/cc:debian13 - <<'END'
FROM debian:trixie-slim
RUN apt-get update \
 && apt-get install -y --no-install-recommends g++ \
 && rm -rf /var/lib/apt/lists/*
END

# 构建镜像，不访问网络
docker build --network=none --pull=false --platform linux/amd64 -t lab5:local .

# 生成初始化令牌并启动；数据保存在名为 course-data 的数据卷里
export COURSE_BOOTSTRAP_TOKEN=$(python3 -c 'import secrets; print(secrets.token_urlsafe(32))')
docker run -d --name course-lab -p 127.0.0.1:8080:8080 \
  --mount source=course-data,target=/data -e COURSE_BOOTSTRAP_TOKEN lab5:local

curl -i http://127.0.0.1:8080/v1/ready
docker logs course-lab
```

- **基础镜像**：编译用 `coursejudge/cc:debian13`，运行用 `debian:trixie-slim`，都由评测机离线提供。
- **依赖**：接口服务只用 C++ 标准库和系统调用，JSON 和 HTTP 解析都在 `src/` 里，所以没有需要离线准备的依赖包。`third_party/` 里的 Dear ImGui 和 stb 只有桌面客户端使用，不进入镜像。
- **启动命令**：`ticketing_api --port 8080 --data /data/ticketing.txt`，监听 `0.0.0.0:8080`，以普通用户 `appuser` 运行。
- **数据**：账号和票种都保存在 `/data`。删除容器后，用原来的数据卷重建，数据仍在。
- **令牌**：初始化令牌只从环境变量 `COURSE_BOOTSTRAP_TOKEN` 读取，不写进镜像、日志和数据文件。

## 接口

完整的请求和错误码见课程的《公共 API 约定》（`实验五-公共API约定-v0.1.yaml`）。

| 方法与路径 | 谁可以调用 | 成功 |
| --- | --- | --- |
| `GET /v1/ready` | 任何人 | 200，是否就绪、是否已初始化 |
| `POST /v1/bootstrap` | 持有初始化令牌 | 201，创建初始管理员 |
| `POST /v1/accounts` | 任何人 | 201，注册普通账号（`participant`） |
| `GET /v1/accounts` | 管理员 | 200，全部账号 |
| `PUT /v1/accounts/{accountId}/access` | 管理员 | 200，修改角色和启停状态 |
| `POST /v1/auth/login` | 任何人 | 200，登录令牌和账号资料 |
| `POST /v1/auth/logout` | 已登录 | 204，当前令牌失效 |
| `GET /v1/me` | 已登录 | 200，当前账号 |
| `POST /v1/item` | 管理员 | 201，新增票种 |
| `GET /v1/item`、`GET /v1/item?id=T7` | 已登录 | 200，票种列表或单个票种 |
| `PATCH /v1/item?id=T7` | 管理员 | 200，修改票价 |
| `DELETE /v1/item?id=T7` | 管理员 | 204，删除票种 |

检查顺序固定为：令牌（401）→ 权限（403）→ 参数和正文（415、400、422）→ 对象是否存在（404）→ 是否冲突（409）。

支持的角色：`participant`（参与者）、`organizer`（组织者）、`checker`（检票员）、`admin`（管理员）。组织者和检票员在 `/v1/item` 上只能查询。

### 业务记录对应票种

`value` 是票种的票价（`TicketType::price`，单位为分）。请求只给出票价，其余数据由服务端补齐：

- **活动和场次**：第一次新增时，自动发布一个“平台自营活动”和一个长期开放的场次，之后的票种都加到这个场次；
- **名称**：“票种 1”“票种 2”……同一场次内不重复；
- **名额**：100。

补齐后交给业务层的函数处理，桌面客户端用的也是这些业务类：

| 接口 | 业务层函数（`ActivityService`） |
| --- | --- |
| 新增 | 首个票种用 `PublishDirectly`，之后用 `AddTicketType` |
| 查询 | `ActiveTicketTypes`、`FindActiveTicketType` |
| 改价 | `SetTicketPrice`，名称、名额和已有报名都不变 |
| 删除 | `CancelTicketType`，即前序实验的“取消票种”：退掉已有报名并通知本人，编号不再使用 |

实验一的 REQ-028 规定本期只提供免费票，所以票价默认为 0，组织者在桌面端仍然只能创建免费票，也没有支付功能。只有管理员能通过接口定价。

### 另外设计的接口：报名（未实现）

`POST /v1/registrations`，由已登录的参与者调用，对应已有的 `RegistrationService::Register`。

- 请求：`{"itemId":"T7"}`
- 成功：201 `{"id":"R12","itemId":"T7","status":"confirmed","ticketCode":"TK-3F2A-91C4"}`；名额已满时 `status` 为 `waiting`，并带上候补排位 `position`。
- 失败：报名已截止，或场次、票种已取消时，返回 409 `REGISTRATION_CLOSED`。
- 重复提交：同一场次每人只能有一份有效报名，再次提交返回 200 和原来的报名。

## 代码结构

```
Dockerfile、.dockerignore    镜像构建
src/
├── api/                     ★ 接口服务
│   ├── api_main             程序入口：参数、环境变量、日志
│   ├── api_service          13 个接口：认证、检查请求、翻译结果
│   └── session_table        登录令牌（只在内存中）
├── http/                    ★ HTTP/1.1：报文解析、响应、事件循环服务器
├── common/                  ★ json、text_util；时间、文件读写、返回结果 Status
├── domain/model             领域模型
├── data/store               数据表、事务、文本文件存取
├── service/                 业务层：账户、活动、审核、报名、检票、评论、统计等模块
├── net/                     套接字封装、桌面客户端的同步协议
├── server/                  桌面客户端的服务器（TCP）
└── ui/、main.cc             Windows 桌面客户端
tests/                       C++ 测试
```

★ 为本次新增。业务层为接口做的改动：
- `Status` 带上失败类别（不合规、没有权限、不存在、冲突等），接口层据此选择状态码；
- `AccountService` 增加初始化平台、修改角色和状态；账号和密码规则改为与公共约定一致，桌面端同样适用；
- `ActivityService` 增加直接发布活动、增加票种、修改票价；
- 数据文件增加票价、账号状态和初始化标记，旧数据文件仍能读取。

## 数据一致性

- **请求逐个处理**：服务器用一个线程的事件循环维护全部连接，业务处理不会交错。同时注册同一用户名，恰好一个成功；慢速连接也不会挡住其他请求。
- **先写磁盘再答复**：每次修改先写临时文件，再替换正式文件，写成功后才返回 2xx。写入失败时内存数据恢复原样，返回 503。
- **登录令牌不落盘**：服务重启后需要重新登录。

## 测试

黑盒测试脚本在代码仓库的 `lab5/test/` 中，没有放进提交包。在 `lab5/` 目录执行：

```bash
bash test/selftest.sh                                    # 按手册场景逐步调用，显示预期和实际结果
python3 test/contract_test.py --image lab5:local         # 黑盒测试：错误处理、并发、重建、强制结束
python3 lab5.py --image lab5:local                       # 课程的公开评测（在评测工具的目录中执行）
```

C++ 测试（Linux 上需要 `libgtest-dev`）：

```bash
cmake -S . -B build-linux && cmake --build build-linux -j 4 && ctest --test-dir build-linux --output-on-failure
```

- `http_test.cc`：JSON、数字换算和 HTTP 报文解析；
- `api_test.cc`：接口规则、重建后数据仍在、写盘失败时回滚、真实连接下的并发；
- `core_test.cc`、`unit_time_test.cc`、`integration_test.cc`、`regression_test.cc`：前序实验的测试；
- `fuzz/fuzz_api.cc`、`fuzz/fuzz_store.cc`：模糊测试入口。

## 桌面客户端（前序实验）

需要 MinGW-w64 g++ 13、CMake 和 Ninja。用 VS Code 打开本目录，或执行：

```bash
cmake --preset mingw-debug
cmake --build --preset mingw-debug
build/debug/ticketing_server.exe        # 先启动服务器，保持运行
build/debug/ticketing_app.exe           # 再启动客户端
```

演示账号的密码均为 `12345678`：`alice`、`bob`、`carol`、`dave`（参与者），`org`、`org2`（组织者），`checker`、`checker2`（检票员），`admin`（管理员）。

不用 Docker 也可以在 Windows 上调试接口服务：设置环境变量 `COURSE_BOOTSTRAP_TOKEN` 后运行 `build/debug/ticketing_api.exe --port 8080 --data api_data.txt`。

## 已知限制

- 密码用加盐的 FNV-1a 迭代哈希保存，仅用于课程演示；真实系统应使用 Argon2 等专门算法。
- 只提供 HTTP，对外部署时应放在支持 HTTPS 的反向代理后面。
