#!/usr/bin/env bash
# 构建 OLED 像素导出工具（宿主机，不涉及 MCU）
#
# 原理：直接编译固件里真实的 bsp_oled.c / gui.c / gui_page.c，
# 把页面画进 s_OledGram，再逐像素写成 BMP。
#
# 用法：
#   bash build.sh           # 只编译
#   bash build.sh run       # 编译并导出全部页面到 out/
#   bash build.sh run 3     # 编译并按 3 倍放大导出
set -e

HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
OUT="$HERE/oled_capture.exe"

# 关键：-I 顺序必须让本目录排在 Board/System、Board/Hardware 之前，
# 这样 bsp_system.h / bsp_periph.h / bsp_dwt.h 会用到本目录的宿主机替代版，
# 而不是固件里那套会拉进 STM32 HAL 的真头文件。
INCS=(
    -I"$HERE"
    -I"$ROOT/Board/Hardware"
    -I"$ROOT/User"
    -I"$ROOT/Board/System"
)

SRCS=(
    "$HERE/oled_capture.c"
    "$HERE/oled_stub.c"
    "$HERE/oled_data_stub.c"
    "$ROOT/Board/Hardware/bsp_oled.c"
    "$ROOT/Board/Hardware/bsp_oled_cn.c"
    "$ROOT/User/gui.c"
    "$ROOT/User/gui_page.c"
)

# gui_page.c 用到 bsp_arm.h 里的符号，但它自己的 include 列表没有，
# 固件里靠 bsp_system.h 间接带进来。宿主机版 bsp_system.h 是精简的，
# 所以用 -include 强制先加载。
gcc -std=c99 -w "${INCS[@]}" -include bsp_arm.h "${SRCS[@]}" -lm -o "$OUT"
echo "built: $OUT"

if [ "$1" = "run" ]; then
    SCALE="${2:-3}"
    ( cd "$HERE" && ./oled_capture.exe out --scale "$SCALE" )
fi
