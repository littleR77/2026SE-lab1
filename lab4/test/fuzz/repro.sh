#!/bin/bash
# 用 ASan/UBSan 版本逐个运行崩溃输入，按崩溃类型和位置归类。
# 用法：bash repro.sh <崩溃目录> <输出前缀>
HERE="$(cd "$(dirname "$0")" && pwd)"
DIR="${1:-$HERE/crashes}"
PREFIX="${2:-$HERE/crash_triage}"
BIN="${BIN:-$HOME/lab4-fuzz/fuzz_store_repro}"
# 不打印符号化的调用栈（每次要十几秒），位置取自 SUMMARY 行。
export UBSAN_OPTIONS=halt_on_error=1
export ASAN_OPTIONS=detect_leaks=0
: > "$PREFIX.full.txt"
for f in "$DIR"/id*; do
  out=$(timeout 20 "$BIN" "$f" 2>&1); code=$?
  kind=$(echo "$out" | grep -m1 -oE "runtime error: .*|ERROR: AddressSanitizer: [a-zA-Z-]+")
  where=$(echo "$out" | grep -m1 "^SUMMARY" | grep -oE "src/[^ ]+:[0-9]+" | head -1)
  echo "$(basename "$f" | cut -c1-9) exit=$code | ${kind:-none} | ${where:-none}" >> "$PREFIX.full.txt"
done
total=$(wc -l < "$PREFIX.full.txt")
{
  echo "崩溃输入 $total 个，按（类型 | 位置）归类："
  cut -d'|' -f2- "$PREFIX.full.txt" | sort | uniq -c | sort -rn
} > "$PREFIX.txt"
cat "$PREFIX.txt"
