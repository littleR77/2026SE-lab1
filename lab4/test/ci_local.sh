#!/bin/bash
# 在本机 Linux（WSL）上按 ci.yml 的步骤走一遍，推送前先确认能通过。
set -e
# 需要与 CI 相同版本的 cpplint：pipx install cpplint==2.0.2
ROOT="$(realpath "$(dirname "$0")/../..")"   # 相当于仓库根目录
cd "$ROOT"
PROJECT_DIR=lab4/project TEST_DIR=lab4/test BUILD_DIR="$HOME/lab4-ci"
echo "== cpplint";  (cd $PROJECT_DIR && "$HOME/.local/bin/cpplint" --recursive --quiet src tests)
echo "== cppcheck"; (cd $PROJECT_DIR && cppcheck --enable=warning --std=c++17 --language=c++ -I src \
  --suppress=missingIncludeSystem --suppress=accessMoved:src/net/connection.cc \
  --inline-suppr --error-exitcode=1 --quiet src)
echo "== build";    cmake -S $PROJECT_DIR -B "$BUILD_DIR" -DCMAKE_BUILD_TYPE=Debug -DENABLE_COVERAGE=ON > /dev/null
cmake --build "$BUILD_DIR" -j "$(nproc)" > /dev/null
echo "== ctest";    (cd "$BUILD_DIR" && ctest --output-on-failure)
echo "== replay";   clang++ -std=c++17 -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined \
  -I $PROJECT_DIR/src $PROJECT_DIR/src/common/*.cc $PROJECT_DIR/src/data/*.cc $PROJECT_DIR/src/domain/*.cc \
  $PROJECT_DIR/src/service/*.cc $PROJECT_DIR/tests/fuzz/fuzz_store.cc -o "$BUILD_DIR/fuzz_store_repro"
status=0
for f in $TEST_DIR/fuzz/crashes/* $TEST_DIR/fuzz/seeds/*; do
  if "$BUILD_DIR/fuzz_store_repro" "$f" > /dev/null 2> "$BUILD_DIR/replay.log"; then echo "ok   $f"; else echo "FAIL $f"; head -5 "$BUILD_DIR/replay.log"; status=1; fi
done
echo "ci_local exit=$status"
exit $status
