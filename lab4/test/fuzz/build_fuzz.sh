#!/bin/bash
# 在 Linux（WSL Ubuntu 24.04）上用 afl-clang-fast++ 编译模糊测试入口。
# 用法：bash build_fuzz.sh <输出目录>
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"
PROJECT="$HERE/../../project"
OUT="${1:-$HOME/lab4-fuzz}"
mkdir -p "$OUT"
SOURCES=$(ls "$PROJECT"/src/common/*.cc "$PROJECT"/src/data/*.cc \
             "$PROJECT"/src/domain/*.cc "$PROJECT"/src/service/*.cc)
# afl 版本：插桩 + AddressSanitizer，用于 afl-fuzz。
AFL_USE_ASAN=1 afl-clang-fast++ -std=c++17 -O1 -g -I "$PROJECT/src" \
  $SOURCES "$PROJECT/tests/fuzz/fuzz_store.cc" -o "$OUT/fuzz_store_afl"
# 复现版本：普通 clang++ + ASan/UBSan，读取一个文件运行一次。
clang++ -std=c++17 -O0 -g -fsanitize=address,undefined -I "$PROJECT/src" \
  $SOURCES "$PROJECT/tests/fuzz/fuzz_store.cc" -o "$OUT/fuzz_store_repro"
echo "built in $OUT"
