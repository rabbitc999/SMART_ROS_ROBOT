#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
OLED 截屏工具：把固件或模拟器导出的显存转成图片。

两种来源，同一个渲染器：

  1. 实机串口  —— 发 `oledb` 命令，收固件回的十六进制显存
  2. 离线模拟  —— 调 Project/Simulation/oled_capture 渲染某个页面

固件侧的约定（见 cmd_user_string.c 的 CMD_StrOledDump）：

    OLEDS <页> <段> <64 个十六进制字符>    # 8 页 x 4 段，每段 32 字节
    OLEDS end

**固件不做任何图片编码**，BMP/PNG 全在这里生成。

分段的理由：固件 CMD_Printf 内部 vsnprintf 到 256 字节临时行缓冲，
一页 128 字节转 hex 是 256 字符，加前缀必超而被截断；一段 32 字节只有
64 个 hex 字符，安全。这是实测踩出来的，不是保守估计。

用法：

    # 实机截屏（COM7，保存到当前目录）
    python oled_shot.py --port COM7

    # 实机截屏，2 倍放大，指定输出
    python oled_shot.py --port COM7 --scale 2 -o shot.png

    # 离线渲染某个页面（页面名可用 --list 查）
    python oled_shot.py --page 主菜单

    # 只列离线可用的页面
    python oled_shot.py --list

    # 把已有的一坨 hex 文本转成图（便于事后分析）
    python oled_shot.py --from-text dump.txt -o shot.png
"""
import argparse
import os
import re
import subprocess
import sys
import time

try:
    from PIL import Image
except ImportError:
    sys.exit("需要 Pillow：pip install pillow")

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
SIM_DIR = os.path.join(ROOT, "Project", "Simulation", "oled_capture")
SIM_EXE = os.path.join(SIM_DIR, "oled_capture.exe")
SIM_SH = os.path.join(SIM_DIR, "build.sh")

OLED_W = 128
OLED_H = 64
PAGES = OLED_H // 8


# ----------------------------------------------------------------------
# 显存 -> 图片
# ----------------------------------------------------------------------

def parse_hex_dump(text):
    """从固件输出里解析出 8 页 x 128 字节的显存。

    协议（见 cmd_user_string.c 的 CMD_StrOledDump）：

        OLEDS <页> <段> <64 个 hex 字符>      # 每页 4 段，每段 32 字节
        OLEDS end

    为什么分 4 段：固件 CMD_Printf 内部 vsnprintf 到 256 字节的临时行缓冲，
    一页 128 字节转 hex 是 256 字符，加前缀必超，会被截断成短行。
    一段 32 字节 → 64 hex 字符，加前缀不到 80 字节，绝不截断。

    返回 dict{page: bytes}，缺页说明数据不完整（调用方报错）。
    """
    segs = {}
    for line in text.splitlines():
        m = re.match(r"\s*OLEDS\s+(\d+)\s+(\d+)\s+([0-9a-fA-F]{64})\s*$", line)
        if not m:
            continue
        page, seg = int(m.group(1)), int(m.group(2))
        if 0 <= page < PAGES and 0 <= seg < 4:
            segs.setdefault(page, {})[seg] = bytes.fromhex(m.group(3))

    pages = {}
    for page, d in segs.items():
        if len(d) == 4:
            pages[page] = b"".join(d[i] for i in range(4))
    return pages


def render_gram(gram, scale=1):
    """把显存渲染成 PIL 图像。

    SSD1306 页地址模式：每字节一位像素，bit0 是最上面那行。
    这里画成白底黑字的 OLED 观感（点亮 = 白），与实机一致。
    """
    img = Image.new("1", (OLED_W * scale, OLED_H * scale), 0)
    px = img.load()
    for page in range(PAGES):
        data = gram.get(page)
        if data is None:
            continue
        for x in range(OLED_W):
            byte = data[x]
            for bit in range(8):
                if byte & (1 << bit):
                    y = page * 8 + bit
                    for sy in range(scale):
                        for sx in range(scale):
                            px[x * scale + sx, y * scale + sy] = 1
    return img


def save_image(img, path):
    ext = os.path.splitext(path)[1].lower()
    if ext not in (".png", ".bmp"):
        path += ".png"
    img.save(path)
    return path


# ----------------------------------------------------------------------
# 来源 1：实机串口
# ----------------------------------------------------------------------

def shot_from_port(port, baud=115200, timeout=3.0, verbose=False):
    try:
        import serial
    except ImportError:
        sys.exit("需要 pyserial：pip install pyserial")

    # COM7 带自动下载电路（DTR->NRST, RTS->BOOT0），打开后必须马上拉低，
    # 否则芯片被送进 bootloader，命令一个都不会执行。
    sp = serial.Serial(port, baud, timeout=0.2)
    # COM7 带自动下载电路（DTR->NRST, RTS->BOOT0）。必须在 open 之后立刻拉低，
    # 否则芯片被复位进 bootloader，命令一条都不会执行。
    sp.dtr = False
    sp.rts = False
    time.sleep(0.8)              # 等设备侧就绪（刚 open 立刻发容易丢首包）
    sp.reset_input_buffer()

    # 先 ping 一次确认链路通，不通就重试，别把"设备没响应"和"命令没实现"混在一起
    alive = False
    for _ in range(3):
        sp.write(b"ping\r\n")
        t0 = time.time()
        while time.time() - t0 < 0.6:
            if sp.in_waiting:
                if b"pong" in sp.read(sp.in_waiting):
                    alive = True
                    break
            time.sleep(0.02)
        if alive:
            break
    if not alive:
        sp.close()
        raise RuntimeError(
            f"{port} 没有响应 ping。请确认：\n"
            f"  - 串口号对不对（板载 USB1 是 COM7）\n"
            f"  - 串口没被别的程序占用\n"
            f"  - 设备已上电")

    # 分 32 次取（8 页 x 4 段），每次只要 32 字节。
    # 为什么这么碎：固件侧一页 128 字节转 hex 就有 256 字符，超过
    # CMD_IO_LINE_SIZE(256) 会被截断；整帧 1 KB 又会撞 stdout 512 字节上限。
    # 实测只有 32 字节/次 这个粒度不会中途丢，PC 端多跑几次换稳定。
    sp.reset_input_buffer()
    texts = []
    for page in range(PAGES):
        for seg in range(4):
            sp.reset_input_buffer()
            sp.write(f"oledb {page} {seg}\r\n".encode())
            buf = []
            deadline = time.time() + timeout
            got = False
            while time.time() < deadline:
                waiting = sp.in_waiting
                if waiting <= 0:
                    time.sleep(0.01)
                    continue
                chunk = sp.read(waiting)
                if not chunk:
                    continue
                piece = chunk.decode("gbk", errors="replace")
                buf.append(piece)
                if verbose:
                    sys.stdout.write(piece)
                if "OLEDS end" in "".join(buf):
                    got = True
                    break
            if not got:
                raise RuntimeError(
                    f"第 {page} 页第 {seg} 段没收到（超时 {timeout}s）。\n"
                    f"请确认固件里有 oledb 命令（{port} 上发 list 看命令表）。")
            texts.append("".join(buf))
    sp.close()
    return "\n".join(texts)


# ----------------------------------------------------------------------
# 来源 2：离线模拟
# ----------------------------------------------------------------------

def ensure_sim():
    """确保 oled_capture.exe 存在，没有就编一次。"""
    if os.path.isfile(SIM_EXE):
        return SIM_EXE
    print("首个运行：正在编译 oled_capture …", file=sys.stderr)
    subprocess.run(["bash", SIM_SH], cwd=SIM_DIR, check=True)
    if not os.path.isfile(SIM_EXE):
        sys.exit(f"编译失败，找不到 {SIM_EXE}")
    return SIM_EXE


def list_sim_pages():
    exe = ensure_sim()
    out = subprocess.run([exe, "--list"], cwd=SIM_DIR,
                         capture_output=True, text=True, errors="replace")
    pages = []
    for line in out.stdout.splitlines():
        m = re.match(r"\s*(\d+)\s+(\S+)\s*$", line)
        if m:
            pages.append((int(m.group(1)), m.group(2)))
    return pages


def shot_from_page(name):
    """离线渲染指定页面，返回 hex 文本形式的显存。

    走 oled_capture 导 1:1 BMP，再读回来——这样"实机"和"离线"
    共用同一个解析与渲染路径，出图风格一定一致。
    """
    exe = ensure_sim()
    tmp = os.path.join(SIM_DIR, "_shot_tmp")
    subprocess.run([exe, tmp, "--scale", "1"], cwd=SIM_DIR,
                   capture_output=True, text=True, errors="replace")

    target = None
    for f in sorted(os.listdir(tmp)):
        if not f.lower().endswith(".bmp"):
            continue
        if name.isdigit():
            if f.startswith(f"{int(name):02d}-"):
                target = os.path.join(tmp, f)
                break
        elif name in f:
            target = os.path.join(tmp, f)
            break
    if target is None:
        avail = [f for f in sorted(os.listdir(tmp)) if f.lower().endswith(".bmp")]
        raise SystemExit(
            f"找不到页面 {name!r}。可用页面：\n  " +
            "\n  ".join(os.path.splitext(a)[0] for a in avail))

    im = Image.open(target).convert("L")
    # 反向还原成 8 页字节
    gram = {}
    for page in range(PAGES):
        data = bytearray(OLED_W)
        for x in range(OLED_W):
            byte = 0
            for bit in range(8):
                if im.getpixel((x, page * 8 + bit)) > 128:
                    byte |= (1 << bit)
            data[x] = byte
        gram[page] = bytes(data)
    return gram


# ----------------------------------------------------------------------
# main
# ----------------------------------------------------------------------

def main():
    ap = argparse.ArgumentParser(
        description="OLED 截屏：实机串口或离线模拟，输出 PNG/BMP")
    src = ap.add_mutually_exclusive_group()
    src.add_argument("--port", help="实机串口，如 COM7（发 oledb 命令取显存）")
    src.add_argument("--page", help="离线渲染指定页面，如 主菜单 或 03")
    src.add_argument("--from-text", help="从已保存的 hex 文本还原成图")
    src.add_argument("--list", action="store_true", help="列出离线可用的页面")

    ap.add_argument("-o", "--out", help="输出文件（默认 shot-<时间>.png）")
    ap.add_argument("--scale", type=int, default=1, help="放大倍数，默认 1")
    ap.add_argument("--baud", type=int, default=115200)
    ap.add_argument("--timeout", type=float, default=3.0,
                    help="实机收数据的超时秒数")
    ap.add_argument("-v", "--verbose", action="store_true")
    args = ap.parse_args()

    scale = max(1, min(args.scale, 16))

    if args.list:
        for idx, name in list_sim_pages():
            print(f"  {idx:2d}  {name}")
        return 0

    out = args.out or f"shot-{time.strftime('%Y%m%d-%H%M%S')}.png"

    if args.port:
        text = shot_from_port(args.port, args.baud, args.timeout, args.verbose)
        gram = parse_hex_dump(text)
        if len(gram) != PAGES:
            raise SystemExit(
                f"显存不完整：收到 {len(gram)}/{PAGES} 页。原始输出见下：\n{text[:800]}")
        img = render_gram(gram, scale)

    elif args.page:
        img = render_gram(shot_from_page(args.page), scale)

    elif args.from_text:
        with open(args.from_text, "r", encoding="utf-8", errors="replace") as fh:
            gram = parse_hex_dump(fh.read())
        if len(gram) != PAGES:
            raise SystemExit(f"文本里只有 {len(gram)}/{PAGES} 页")
        img = render_gram(gram, scale)

    else:
        ap.print_help()
        return 1

    path = save_image(img, out)
    print(f"已保存 {path}  ({img.width}x{img.height})")
    return 0


if __name__ == "__main__":
    sys.exit(main())
