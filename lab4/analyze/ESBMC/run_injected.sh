#!/bin/bash
# 对注入缺陷的版本运行 ESBMC。
D="$(cd "$(dirname "$0")" && pwd)"
bash "$D/run_one.sh" injected_null --unwind 8 --no-unwinding-assertions
bash "$D/run_one.sh" injected_leak --memory-leak-check --unwind 8 --no-unwinding-assertions
bash "$D/run_one.sh" injected_double_free --unwind 20 --no-unwinding-assertions
