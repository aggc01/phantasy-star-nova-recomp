#!/bin/bash
# save_import_cli.exe (runtime/ui/save_import.c + save_backups.c) with the toolchain runtime/build.py uses for Windows.
#   bash dev/psnova/tests/build_save_import_cli.sh [out]   (default build/save_import_cli.exe)
set -e
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); RT=$ROOT/runtime
WT=${ATIV_WIN_TOOLCHAIN:-$ROOT/toolchain}
OUT=${1:-$ROOT/build/save_import_cli.exe}; mkdir -p "$(dirname "$OUT")"
"$WT/llvm-mingw/bin/x86_64-w64-mingw32-clang.exe" -O1 -Wall -D_FILE_OFFSET_BITS=64 -D_POSIX_THREAD_SAFE_FUNCTIONS \
  -include "$RT/platform/win32_compat.h" -I "$WT/zlib/include" -I "$RT/core" -I "$RT/ui" \
  "$ROOT/dev/psnova/tests/save_import_cli.c" "$RT/ui/save_import.c" "$RT/ui/save_backups.c" "$RT/platform/win32_compat.c" \
  "$RT/platform/platform_win32.c" -I "$RT/platform" \
  -L "$WT/zlib/lib" -lz -lshell32 -lpthread -lwinmm -lws2_32 -static -o "$OUT"
echo "built $OUT"
