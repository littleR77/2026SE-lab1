#!/bin/bash
# 运行 AFL++：bash run_fuzz.sh <秒数> [输出目录]；BIN 环境变量指定程序所在目录（默认 $HOME/lab4-fuzz）。
HERE="$(cd "$(dirname "$0")" && pwd)"
BIN="${BIN:-$HOME/lab4-fuzz}"
SECONDS_TO_RUN="${1:-900}"
for s in "$HERE"/seeds/*; do
  "$BIN/fuzz_store_repro" "$s"; echo "seed $(basename "$s") exit=$?"
done
export AFL_SKIP_CPUFREQ=1 AFL_I_DONT_CARE_ABOUT_MISSING_CRASHES=1 AFL_NO_UI=1
OUTDIR="${2:-$BIN/out}"
rm -rf "$OUTDIR"
timeout $((SECONDS_TO_RUN + 60)) afl-fuzz -i "$HERE/seeds" -o "$OUTDIR" \
  -x "$HERE/tags.dict" -m none -V "$SECONDS_TO_RUN" -- "$BIN/fuzz_store_afl" \
  > "$BIN/afl.log" 2>&1
echo "afl-fuzz exit=$?"
tail -5 "$BIN/afl.log"
cat "$OUTDIR/default/fuzzer_stats" | grep -E "execs_done|execs_per_sec|saved_crashes|saved_hangs|corpus_count|run_time|bitmap_cvg"
ls "$OUTDIR/default/crashes" | head -30
