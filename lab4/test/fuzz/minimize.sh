#!/bin/bash
# 取最小的崩溃输入，用 afl-tmin 最小化，结果写到 minimal_crash.txt。
HERE="$(cd "$(dirname "$0")" && pwd)"
BIN="${BIN:-$HOME/lab4-fuzz}"
smallest=$(ls -S "$HERE"/crashes/id* | tail -1)
echo "smallest: $(basename "$smallest") $(wc -c < "$smallest") bytes"
AFL_SKIP_CPUFREQ=1 afl-tmin -i "$smallest" -o "$HERE/minimal_crash.txt" -m none -- "$BIN/fuzz_store_afl" > "$BIN/tmin.log" 2>&1
echo "tmin exit=$?"; wc -c "$HERE/minimal_crash.txt"
bash "$HERE/stack_example.sh" "$HERE/minimal_crash.txt" > "$HERE/minimal_crash_stack.txt"
cat "$HERE/minimal_crash_stack.txt"
