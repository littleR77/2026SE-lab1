#!/bin/bash
# 依次运行各个验证入口，输出保存在 logs/ 下。
cd "$(dirname "$0")"
mkdir -p logs
ESBMC=${ESBMC:-/opt/esbmc/release/bin/esbmc}
SRC=../../project/src
run() {
  name=$1; shift
  echo "== $name: esbmc $*" | tee logs/$name.txt
  ( cd harness && timeout 900 "$ESBMC" "$name.cc" -I ../$SRC "$@" ) >> logs/$name.txt 2>&1
  echo "exit=$?" >> logs/$name.txt
  grep -E "VERIFICATION|properties failed|Violated property|^  FAILED" logs/$name.txt | head -20
}
run time_harness    --overflow-check --unwind 8 --no-unwinding-assertions
run time_unbounded  --overflow-check --unwind 8 --no-unwinding-assertions --multi-property
run parse_harness   --overflow-check --unwind 20 --no-unwinding-assertions
run address_harness --unwind 10 --no-unwinding-assertions
