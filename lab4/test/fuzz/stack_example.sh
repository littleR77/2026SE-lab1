#!/bin/bash
# 打印一个崩溃输入的完整调用栈（符号化较慢）。
HERE="$(cd "$(dirname "$0")" && pwd)"
ASAN_SYMBOLIZER_PATH=/usr/lib/llvm-18/bin/llvm-symbolizer ASAN_OPTIONS=detect_leaks=0 \
UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 "${BIN:-$HOME/lab4-fuzz}/fuzz_store_repro" "$1" 2>&1 \
  | sed -E 's#/mnt/[^ ]*/lab4/test/fuzz/\.\./\.\./#lab4/#g; s#std::__cxx11::basic_string<char, std::char_traits<char>, std::allocator<char>>#std::string#g'
