#!/usr/bin/env bash
# 编译并运行核心模块单元测试（Linux 可直接跑）
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

CC="${CC:-gcc}"
OUT="${OUT:-/tmp/pb_test_core}"
ALLSRC="${ALL:-0}"
WERROR="${WERROR:-0}"

if ! command -v "$CC" >/dev/null 2>&1; then
    echo "未找到编译器：$CC" >&2
    exit 1
fi

# 默认只编译测试覆盖的四个核心模块；src/core 下其他模块依赖 Windows 头文件，
# 需要全量编译时用 ALL=1。
if [ "$ALLSRC" = "1" ]; then
    SRCS=(tests/test_core.c src/core/*.c)
else
    SRCS=(tests/test_core.c
          src/core/common.c
          src/core/str.c
          src/core/ver.c
          src/core/json.c)
fi

CFLAGS=(-std=c11 -Wall -Wextra -O1 -Isrc -Isrc/core)
if [ "$WERROR" = "1" ]; then
    CFLAGS+=(-Werror)
fi

echo "编译器：$CC"
echo "源文件：${#SRCS[@]} 个"
"$CC" "${CFLAGS[@]}" -o "$OUT" "${SRCS[@]}"
echo "编译完成：$OUT"
echo "运行测试："
"$OUT"
