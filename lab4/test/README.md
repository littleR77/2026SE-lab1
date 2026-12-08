# test 目录说明

所有脚本都在 Linux 上运行（本实验使用 WSL Ubuntu 24.04），需要先安装：

```bash
sudo apt-get install cmake g++ clang libgtest-dev gcovr cppcheck afl++
```

| 文件 | 作用 |
|---|---|
| `run_tests.sh` | 开启覆盖率编译，运行单元测试、集成测试、回归测试和 core_test，生成 `coverage/` |
| `run_regression.sh <日志名>` | 只编译并运行回归测试（修复前后各运行一次，日志在 `logs/`） |
| `ci_local.sh` | 按 `project/.github/workflows/ci.yml` 的步骤在本机运行一遍 |
| `fuzz/build_fuzz.sh` | 用 afl-clang-fast++ 编译模糊测试入口，并编译 ASan/UBSan 复现版本 |
| `fuzz/run_fuzz.sh <秒数> [输出目录]` | 运行 AFL++ |
| `fuzz/save_run.sh <afl 输出目录> <名称>` | 保存一次运行的统计；名称为 `before_fix` 时同时复制崩溃输入（文件名中的冒号换成下划线） |
| `fuzz/repro.sh [崩溃目录] [输出前缀]` | 逐个复现崩溃输入并按崩溃位置归类 |
| `fuzz/minimize.sh` | 用 afl-tmin 最小化最小的崩溃输入，得到 `minimal_crash.txt` |
| `fuzz/stack_example.sh <输入>` | 打印一个输入的完整调用栈 |

## 目录

- `logs/`：各次测试的输出。`defect_version_*` 是版本号缺陷修复前后的 core_test 结果，`regression_*_fix.txt` 是回归测试修复前后的结果。
- `coverage/`：`unit/index.html` 为只运行单元测试时 `time_util.cc` 的详细覆盖率；`all_tests.txt` 为全部测试合计的覆盖率（不含界面层）。
- `fuzz/`：
  - `seeds/`：种子；`tags.dict`：字典。
  - `crashes/`：修复前找到的崩溃输入。
  - `crash_triage*.txt`：崩溃输入的归类结果。
  - `minimal_crash.txt`、`minimal_crash_stack.txt`：最小化后的崩溃输入及其调用栈。
  - `stats_*_fix.txt`：AFL++ 的统计。
- `screenshots/`：错误提示框修复前后的截图。
