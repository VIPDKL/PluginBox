#!/usr/bin/env bash
# 一键：生成测试包 -> 编译 -> 运行
set -euo pipefail

cd "$(dirname "$0")/.."
root=$(pwd)
cc=${CC:-gcc}
out=/tmp/pbtest

if ! command -v "$cc" >/dev/null 2>&1; then
    echo "缺少编译器：$cc" >&2
    exit 1
fi

for f in src/core/common.c src/core/str.c src/pack/zip.c tests/test_zip.c; do
    if [ ! -f "$f" ]; then
        echo "缺少源文件：$root/$f（core 模块需先合入）" >&2
        exit 1
    fi
done

mkdir -p "$out"

echo "[1/3] 生成测试包"
python3 tests/make_zips.py

echo "[2/3] 编译"
"$cc" -std=c11 -Wall -Wextra -O1 -Isrc -Isrc/core -Isrc/pack \
    tests/test_zip.c src/pack/zip.c src/core/common.c src/core/str.c \
    -o "$out/test_zip"

echo "[3/3] 运行"
"$out/test_zip"
