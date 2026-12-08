#!/bin/bash
# 保存一次 AFL++ 运行的统计和崩溃输入：bash save_run.sh <afl 输出目录> <名称>
HERE="$(cd "$(dirname "$0")" && pwd)"
OUT="$1"; NAME="$2"
grep -E "run_time|execs_done|execs_per_sec|corpus_count|bitmap_cvg|edges_found|total_edges|saved_crashes|saved_hangs|afl_version" \
  "$OUT/default/fuzzer_stats" > "$HERE/stats_$NAME.txt"
if [ "$NAME" = before_fix ]; then
  rm -rf "$HERE/crashes"; mkdir -p "$HERE/crashes"
  # AFL++ 的文件名含冒号和逗号，Windows 不允许冒号，复制时换成下划线
  for f in "$OUT"/default/crashes/id*; do
    cp "$f" "$HERE/crashes/$(basename "$f" | tr ':,' '__')"
  done
fi
cat "$HERE/stats_$NAME.txt"; ls "$HERE/crashes" | wc -l
