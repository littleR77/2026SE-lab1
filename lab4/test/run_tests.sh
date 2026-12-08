#!/bin/bash
# 在 Linux 上编译并运行全部测试，生成覆盖率报告。
# 用法：bash run_tests.sh [构建目录]
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"
PROJECT="$(realpath "$HERE/../project")"
BUILD="${1:-$HOME/lab4-cov}"
cmake -S "$PROJECT" -B "$BUILD" -DCMAKE_BUILD_TYPE=Debug -DENABLE_COVERAGE=ON > /dev/null
cmake --build "$BUILD" -j 8 > /dev/null
cd "$BUILD"
find . -name '*.gcda' -delete
./unit_tests | tee "$HERE/logs/unit_tests.txt"
# 只运行单元测试时 time_util.cc（被测函数所在文件）的覆盖率
gcovr -r "$PROJECT" --object-directory "$BUILD" --filter "$PROJECT/src/common/time_util\.cc"   --txt "$HERE/coverage/unit_time_util.txt" --txt-metric branch   --html-details "$HERE/coverage/unit/index.html" --print-summary   | tee "$HERE/coverage/unit_summary.txt"
gcovr -r "$PROJECT" --object-directory "$BUILD" --filter "$PROJECT/src/common/time_util\.cc"   --txt "$HERE/coverage/unit_time_util_lines.txt"
./integration_tests | tee "$HERE/logs/integration_tests.txt"
./regression_tests | tee "$HERE/logs/regression_tests.txt"
./ticketing_tests | tee "$HERE/logs/core_tests.txt" | tail -3
# 三组测试合计的覆盖率（不含界面层）
gcovr -r "$PROJECT" --object-directory "$BUILD" --filter "$PROJECT/src/"   --exclude "$PROJECT/src/ui/" --exclude "$PROJECT/src/main\.cc"   --txt "$HERE/coverage/all_tests.txt" --print-summary   | tee "$HERE/coverage/all_summary.txt"
