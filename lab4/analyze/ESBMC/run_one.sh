#!/bin/bash
# 单独运行一个验证入口：bash run_one.sh <名字> <esbmc 参数...>
cd "$(dirname "$0")"
mkdir -p logs
name=$1; shift
echo "== $name: esbmc $*" > logs/$name.txt
( cd harness && timeout 1500 /opt/esbmc/release/bin/esbmc "$name.cc" -I ../../../project/src "$@" ) >> logs/$name.txt 2>&1
echo "exit=$?" >> logs/$name.txt
grep -E "VERIFICATION|properties failed|^  FAILED|PARSING ERROR" logs/$name.txt | head
