#!/usr/bin/env bash
# OLED 截屏：一条命令搞定
#
#   bash shot.sh                    实机截屏（COM7），1 倍
#   bash shot.sh 2                  实机截屏，2 倍放大
#   bash shot.sh 3 shot.png         实机截屏，3 倍，指定输出
#   bash shot.sh --page 主菜单      离线渲染某页（不用板子）
#   bash shot.sh --list             列出离线可用的页面
#   bash shot.sh --port COM8        指定串口
#
# 实机走 oledb 命令取显存，离线走 Simulation/oled_capture 渲染，
# 两者最后都走 oled_shot.py 的同一个渲染器，出图风格一致。
set -e

HERE="$(cd "$(dirname "$0")" && pwd)"
# Git Bash 里 `python3` 常指向 Microsoft Store 的占位别名（运行会弹商店），
# 所以要真的验证它跑得起来，而不是只看 command -v 有没有。
PY=""
for cand in python python3 py; do
    if command -v "$cand" >/dev/null 2>&1 &&
       "$cand" -c "import sys, PIL" >/dev/null 2>&1; then
        PY="$cand"
        break
    fi
done
if [ -z "$PY" ]; then
    echo "找不到可用的 Python（需要带 Pillow）。装一下：pip install pillow" >&2
    exit 1
fi

SCALE=1
OUT=""
PORT="COM7"
PAGE=""
EXTRA=()

while [ $# -gt 0 ]; do
    case "$1" in
        --page) PAGE="$2"; shift 2 ;;
        --port) PORT="$2"; shift 2 ;;
        --list) EXTRA+=(--list); shift ;;
        -h|--help)
            sed -n '2,12p' "$0" | sed 's/^# \?//'
            exit 0 ;;
        [0-9]) SCALE="$1"; shift ;;
        *) OUT="$1"; shift ;;
    esac
done

if [ ${#EXTRA[@]} -gt 0 ]; then
    "$PY" "$HERE/oled_shot.py" "${EXTRA[@]}"
    exit 0
fi

if [ -n "$PAGE" ]; then
    "$PY" "$HERE/oled_shot.py" --page "$PAGE" \
        --scale "$SCALE" ${OUT:+-o "$OUT"}
else
    "$PY" "$HERE/oled_shot.py" --port "$PORT" \
        --scale "$SCALE" ${OUT:+-o "$OUT"}
fi
