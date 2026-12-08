# 大模型代码分析：提示词与过程

本目录对应实验模板中的 `ChatGPT` 文件夹。实验使用的大模型是 Claude（Claude Code 桌面版中的 Claude Opus 5.5），所以目录名为 `Claude`。

## 1. 使用方式

- 本机没有可以非交互调用的 `claude` 命令行，因此分析是在 Claude Code 会话中完成的：模型可以直接读取 `project/src` 下的源码，并用 grep 查看调用关系。
- 分析分两轮：
  1. **第一轮**：审查原始代码（`project/src`）。
  2. **第二轮**：审查注入缺陷后的两个文件（`analyze/injected/project/src/common/time_util.cc` 和 `analyze/injected/project/src/service/scheduler.cc`）。
- 注意：注入缺陷的补丁也是在同一个会话里生成的，模型事先知道注入位置，所以第二轮不是盲测。如果要盲测，应在一个全新的会话里只贴出注入后的文件，再使用下面的提示词。

## 2. 提示词设计

设计思路：

1. **给出角色和背景**：说明这是 C++17 的单机加联网程序；服务器接受客户端上传的整份数据。这样模型才会把"上传的数据不可信"考虑进去。
2. **限定关注范围**：只报会导致崩溃、数据错误、安全问题或功能错误的缺陷，不报代码风格问题。避免像 Cppcheck 那样输出大量 style 报告。
3. **要求给出证据**：每条报告都要写出触发路径（从哪个入口、什么输入走到这一行）。没有触发路径的报告要标为"低置信度"，便于人工排除误报。
4. **固定输出格式**：使用与实验要求一致的 JSON 字段（CWE、name、File、Line、At），再加 `evidence` 和 `confidence` 两个字段，方便整理成 TP/FP 文件。

第一轮提示词：

```text
你是一名 C++ 安全审计工程师。请审查 project/src 下的“校园活动票务系统”源码。
背景：
- C++17，客户端用 Dear ImGui，服务器 ticketing_server 保存权威数据；
- 客户端用 TCP 报文 "TKT1 <命令> <版本> <长度>\n<正文>" 与服务器通信，
  PUT 命令会上传整份数据文件，服务器只用 Store::Parse 检查格式后就替换自己的数据；
- 数据层 Store 用 FindActivity/FindSession/... 按编号查找，找不到时返回 nullptr。
要求：
1. 只报告可能导致崩溃、未定义行为、数据不一致、越权或功能错误的缺陷，不报告命名、
   const、STL 算法替换之类的风格问题。
2. 每条报告给出触发路径：从哪个入口函数、在什么输入或状态下到达该行。
   说不出触发路径的标记 confidence 为 low。
3. 用 JSON 输出，键为编号，字段为：
   CWE、name（一句话描述）、File、Line、At（所在函数）、evidence（触发路径）、
   confidence（high/medium/low）。
4. 最多输出 10 条，按严重程度排序。
```

第二轮提示词：

```text
下面两个文件来自同一个项目，可能含有内存管理和空指针相关的缺陷。
请按第一轮相同的要求与格式审查 time_util.cc 和 scheduler.cc，
特别关注：内存泄漏（CWE-401）、重复释放（CWE-415）、空指针解引用（CWE-476）。
```

## 3. 第一轮输出（整理后）

模型给出 8 条报告，见下表。

| 编号 | CWE | 位置 | 描述 | 置信度 |
|---|---|---|---|---|
| 1 | CWE-476 | registration_service.cc:220 `CancelScope` | 报名记录引用了不存在的场次时，`session` 为空仍被解引用。服务器接受客户端上传的任意数据并分发给所有客户端，之后取消相关活动的客户端会崩溃。 | high |
| 2 | CWE-20 | activity_service.cc:257 `RequestChange` | 修改申请只检查了各时间之间的先后关系，没有检查新开始时间是否晚于当前时间，可以把活动改到过去。 | high |
| 3 | CWE-838 | main.cc:192 `Run` | `MessageBoxA` 按系统代码页（GBK）解释 UTF-8 字符串，错误提示显示为乱码。 | high |
| 4 | CWE-862 | data_server.cc:96 `DataServer::Handle` | PUT 不校验上传者身份和权限，任何能连上端口的人都可以替换全部数据。 | medium |
| 5 | CWE-400 | data_server.cc:122 `DataServer::Serve` | 单线程逐个处理连接，每个连接超时 5 秒，一个慢客户端会阻塞其他人。 | medium |
| 6 | CWE-476 | review_service.cc:77 `ReviewService::ApproveChange` | `session`、`activity` 由 Find 返回，未判空就解引用。 | medium |
| 7 | CWE-125 | time_util.cc:84 `FormatShort` | `text[2]` 没有检查长度，`FormatTime` 返回值过短时越界。 | low |
| 8 | CWE-190 | protocol.cc:50 `ReceivePacket` | 版本号允许 19 位数字，超过 int64 范围时 `strtoll` 饱和为最大值。 | low |

## 4. 人工核对（最多 5 条）

| 编号 | 结论 | 核对过程 |
|---|---|---|
| 1 | TP | 模糊测试（15 分钟）独立产生了 155 个崩溃输入，ASan/UBSan 报告的位置全部是 registration_service.cc:220。 |
| 2 | TP | 编写单元测试：组织者把场次开始时间改为当前时间之前，修复前 `RequestChange` 返回成功（见 test/logs/defect_past_change_before_fix.txt）。 |
| 3 | TP | 核对代码：`opened.message()` 和标题字面量都是 UTF-8 字节，而 `MessageBoxA` 按系统 ANSI 代码页（中文系统为 GBK）解释，修复前离线模式打开损坏的数据文件，弹窗显示乱码。 |
| 6 | FP | 函数开头调用的 `ChangeBlocker` 在活动或场次不存在时返回"活动或场次不存在"，`ApproveChange` 随即返回，所以解引用前两者一定非空。模型没有跟进这一层调用。 |
| 7 | FP | `FormatTime` 使用 `"%04d-%02d-%02d %02d:%02d"`，输出至少 16 个字符，`substr(5)` 之后至少 11 个字符，`text[2]` 不会越界。 |

第 4、5、8 条没有逐条核对：第 4 条属于设计缺陷（实验三的联网版没有做服务器端鉴权），在报告中讨论；第 5、8 条影响较小。

## 5. 第二轮输出（注入缺陷）

| 注入缺陷 | 模型是否报出 | 报告位置 |
|---|---|---|
| FormatTime 内存泄漏（CWE-401） | 是 | time_util.cc:77，年份越界的分支提前返回，没有 `delete[] buffer` |
| ParseTime 重复释放（CWE-415） | 是 | time_util.cc:120 释放后没有 return，time_util.cc:123 再次释放 |
| WeekdayName 空指针（CWE-476） | 是 | time_util.cc:100，`index < 6` 使周六得到 nullptr，随后被 `strlen` 解引用 |
| 调度器空指针（CWE-476） | 是 | scheduler.cc:19，删去 `activity == nullptr` 判断后，活动不存在时 `activity->status` 解引用 |
