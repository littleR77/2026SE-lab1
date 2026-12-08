# 活动现场 · 活动票务与报名系统（实验四：分析、测试与修复后的版本）

根据实验二的模块划分和 UML 图实现的 Windows 桌面程序，使用 C++17 编写。
- **界面**：Dear ImGui，Win32 + DirectX 11 后端，沿用实验二的天空蓝毛玻璃风格和吉祥物；
- **在线**：服务器程序 `ticketing_server.exe` 保存唯一一份公共数据，每个人的桌面程序连接同一台服务器，
  看到并修改的是同一份活动、报名和评论数据；
- **时间**：统一使用北京时间（UTC+8），与电脑所在时区无关。

## 环境

| 工具 | 版本 | 说明 |
| --- | --- | --- |
| g++（MinGW-w64） | 13.2 | 需要在 PATH 中 |
| CMake | ≥ 3.20 | |
| Ninja | 任意 | CMakePresets 使用 Ninja 生成器 |
| VS Code 扩展 | — | C/C++、CMake Tools |
| cpplint | 2.0 | `pip install cpplint`，仅用于代码风格检查 |

## 在 VS Code 中编译运行

1. 用 VS Code 打开本目录（`code/`）。CMake Tools 会读取 `CMakePresets.json`，选择配置预设 **MinGW g++ · Debug**。
2. 编译：按 `F7`，或运行任务“构建”。
3. 先运行任务“运行服务器”，再运行客户端：选择启动目标 `ticketing_app`。
   - 按 `Shift+F5` 直接运行；
   - 按 `F5` 用 gdb 调试（配置见 `.vscode/launch.json`）。
4. 测试：运行任务“运行测试”，或执行 `ctest --preset mingw-debug`。
5. 代码风格检查：运行任务“代码风格检查（cpplint）”。

命令行等价操作：

```bash
cmake --preset mingw-debug
cmake --build --preset mingw-debug
ctest --preset mingw-debug
build/debug/ticketing_server.exe        # 另开一个终端，保持运行
build/debug/ticketing_app.exe
python -m cpplint --recursive src tests
```

## 在线使用

1. 在一台电脑上运行 `ticketing_server.exe`（控制台窗口）。
   - 默认端口 7878，数据保存在 exe 旁的 `server_data.txt`；
   - 可以用 `--port <端口>`、`--data <文件>` 修改；
   - 窗口会列出本机地址，并打印每次修改（谁做了什么）。按 Ctrl+C 退出。
2. 每个人运行 `ticketing_app.exe`，在登录页“服务器”一栏填写服务器地址（例如 `192.168.1.5:7878`）并点“连接”。
   - 地址会保存在 exe 旁的 `server.txt`，下次自动连接；
   - 同一台电脑使用默认的 `127.0.0.1:7878` 即可；
   - 也可以用命令行参数 `--server <地址:端口>` 指定。
3. 导航栏右侧显示北京时间和“● 在线 / ● 离线”。离线时可以浏览，修改会提示失败，连上后自动恢复。

其他电脑要能访问服务器所在电脑的端口：
- 同一局域网（同一 Wi-Fi / 校园网）可以直接连，第一次运行服务器时 Windows 防火墙会询问，需要允许；
- 不在同一网络时，需要把服务器放在有公网地址的电脑（如云服务器）上，或使用内网穿透工具。

**同步方式**：
- 客户端每秒向服务器询问一次数据版本，有变化就取回最新数据；
- 修改时在本地数据上执行业务操作，连同所基于的版本号上传；
- 如果别人先改了数据，服务器拒绝并返回最新数据，客户端在最新数据上重做一次。

所以两个人同时抢最后一张票，也只有一人成功，另一人进入候补。

**定时处理**：服务器每 15 秒按北京时间处理一次报名截止后候补失效、场次结束后标记缺席、活动结束等事件。

**单机运行**：`ticketing_app.exe --offline` 不连接服务器，数据保存在 exe 旁的 `ticketing_data.txt`。

## 演示账号

服务器第一次运行时会写入演示数据。数据按启动当天平移，例如“草坪音乐会”总在 4 天后举行。各账号的密码均为 `123456`：

| 账号 | 角色 | 显示名 |
| --- | --- | --- |
| alice、bob、carol、dave | 参与者 | 小雨、小鹿、林同学、阿明 |
| org、org2 | 组织者 | 文艺部、陶艺社 |
| checker、checker2 | 检票员 | 阿杰、小林 |
| admin | 管理员 | 平台管理员 |

**重置数据**：关闭服务器，删除 `server_data.txt` 后重新运行服务器，即可按当天日期重新生成演示数据。

## 代码结构与实验二模块的对应

```
src/
├── main.cc                  客户端入口：窗口、DirectX 11、主循环
├── common/                  时间工具与北京时间时钟、文件读写、返回结果 Status
├── domain/model.*           领域模型（对应实验二类图）
├── data/store.*             S2 数据持久化：数据表、事务、文本文件存取
├── service/                 业务层，每个模块一组 .h/.cc
│   ├── account_service      M1 账户与权限
│   ├── activity_service     M2 活动管理（含 M7 检票员分配）
│   ├── review_service       M3 活动审核
│   ├── query_service        M4 活动查询
│   ├── registration_service M5 报名与候补 + M6 票券
│   ├── checkin_service      M7 检票签到
│   ├── notifier             M8 消息通知
│   ├── comment_service      M9 评论与评分
│   ├── favorite_service     M10 收藏与个人中心
│   ├── stats_service        M11 名单与统计
│   ├── audit_log            M12 操作日志
│   ├── scheduler            S1 定时调度
│   └── system               组装以上模块，并写入演示数据
├── net/                     网络：TCP 封装、报文格式、客户端与服务器的数据同步
├── server/                  服务器：保存公共数据、处理请求、按北京时间定时调度
└── ui/                      表现层，对应实验二的 10 个界面
    ├── theme.*              颜色、卡片、标签、按钮和吉祥物
    ├── app.*                页面框架：导航栏、提示条、提交修改（Run）
    ├── screens_public.cc    界面 1～3：登录、活动广场、活动详情
    ├── screens_personal.cc  界面 4～6：我的票券、消息与收藏、检票
    └── screens_manage.cc    界面 7～10：活动编辑、名单统计、审核台、平台统计
tests/core_test.cc           业务规则与网络同步测试（19 组，195 项检查）
third_party/                 Dear ImGui v1.92.9b（MIT 许可）、stb_image（公有领域）
assets/mascot.png            吉祥物图片
```

### 与实验二设计的差异

- 实验二是浏览器 / 服务器结构，本次按实验要求实现为桌面程序加服务器：
  - 接口层（HTTP API）换成了自定义的 TCP 报文，只传整份数据和版本号；
  - 业务层在客户端执行，服务器只检查版本、保存数据和运行定时调度；
  - 数据库换成了文本文件加内存事务。
- 实验二的手机界面在桌面程序中改为桌面布局，功能不变。

## 代码风格

遵守 Google C++ 风格，用 cpplint 检查（配置见 `CPPLINT.cfg`，第三方代码不检查）。
- 当前 `src/` 和 `tests/` 的检查结果为 0 个问题；
- 用 `-Wall -Wextra` 编译，没有警告。

## 实验四新增内容

- **Linux 支持**：数据层、业务层、网络层和服务器可以在 Linux 上编译（`file_util.cc`、`socket.cc`、
  `server_main.cc` 增加了 POSIX 实现）；界面程序仍只在 Windows 上编译。
- **测试**（需要 GTest，Linux 上 `apt install libgtest-dev`）：
  - `tests/unit_time_test.cc`：时间工具的单元测试，15 个用例；
  - `tests/integration_test.cc`：多客户端连接同一服务器的集成测试，7 个用例；
  - `tests/regression_test.cc`：实验四修复的缺陷对应的回归测试，3 个用例；
  - `tests/fuzz/fuzz_store.cc`：AFL++ 模糊测试入口。
- **覆盖率**：`cmake -DENABLE_COVERAGE=ON` 后运行测试，再用 gcovr 统计。
- **持续集成**：`.github/workflows/ci.yml`（放到仓库根目录后生效）。

在 Linux 上编译并运行全部测试：

```bash
cmake -S . -B build-linux -DCMAKE_BUILD_TYPE=Debug
cmake --build build-linux -j
cd build-linux && ctest --output-on-failure
```
