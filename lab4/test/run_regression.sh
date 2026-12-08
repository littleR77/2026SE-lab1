#!/bin/bash
# 编译并运行回归测试：bash run_regression.sh <日志文件名>
HERE="$(cd "$(dirname "$0")" && pwd)"
PROJECT="$(realpath "$HERE/../project")"
BUILD="$HOME/lab4-build"
cmake -S "$PROJECT" -B "$BUILD" > /dev/null && cmake --build "$BUILD" -j 8 2>&1 | grep -E "error|warning" 
cd "$BUILD" && ./regression_tests 2>&1 | tee "$HERE/logs/$1"
echo "exit=${PIPESTATUS[0]}" | tee -a "$HERE/logs/$1"
