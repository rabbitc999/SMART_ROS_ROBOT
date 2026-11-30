#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
STM32F4 串口 ISP 烧录（AN3155 系统 bootloader 协议）

用途：调试探针不可用时，走 COM7（CH9102，USART1，带一键下载电路）烧固件。
  用法：
    python Project/CMake/isp_flash.py                 # 默认 COM7 / 115200，烧 Project/CMake/obj/firmware.bin
    python Project/CMake/isp_flash.py COM7 230400
    python Project/CMake/isp_flash.py COM7 115200 --no-erase     # 只写不擦（调试用）

流程：进 bootloader -> Sync -> GetID -> MassErase -> WriteMemory -> ReadMemory 回读校验 -> Go

注意：DTR/RTS 的极性各家一键下载电路不一样，脚本里对几组组合逐一尝试，
      只要有一组能收到 sync 的 ACK 就继续。
"""

import os
import sys
import time

import serial

ACK = 0x79
NACK = 0x1F

DEFAULT_PORT = "COM7"
DEFAULT_BAUD = 115200
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
DEFAULT_BIN = os.path.join(ROOT, "Project", "CMake", "obj", "firmware.bin")

# STM32F407VE 的 product id（PID）
KNOWN_PIDS = {
    0x0413: "STM32F407xx (512KB)",
    0x0414: "STM32F405xx/407xx",
    0x0419: "STM32F429xx",
}


def checksum(data: bytes) -> int:
    c = 0
    for b in data:
        c ^= b
    return c & 0xFF


def wait_for_port(port: str, timeout_s: float) -> bool:
    """等指定串口出现。插拔 USB 后 Windows 枚举有延迟，靠轮询比死等固定时间可靠。"""
    from serial.tools import list_ports

    deadline = time.time() + timeout_s
    print("[ISP] 等待 %s 出现，最长 %.0f 秒..." % (port, timeout_s))
    while time.time() < deadline:
        if any(p.device == port for p in list_ports.comports()):
            print("[ISP] %s 已就绪" % port)
            time.sleep(0.6)
            return True
        time.sleep(0.5)
    return False


class Isp:
    def __init__(self, port: str, baud: int):
        self.ser = serial.Serial(port, baud, timeout=0.2,
                                 bytesize=8, parity="E", stopbits=1)
        # 打开时先释放，避免把板子按在复位上
        self.ser.rts = False
        self.ser.dtr = False
        time.sleep(0.3)
        self.ser.reset_input_buffer()
        self.ser.reset_output_buffer()

    def close(self):
        try:
            self.ser.rts = False
            self.ser.dtr = False
        except Exception:
            pass
        self.ser.close()

    # ---------------- 底层 ----------------
    def wait_ack(self, timeout: float = 1.0):
        """返回 True=ACK, False=NACK/超时"""
        old = self.ser.timeout
        self.ser.timeout = timeout
        try:
            b = self.ser.read(1)
        finally:
            self.ser.timeout = old
        self.last_byte = b[0] if len(b) == 1 else -1
        return len(b) == 1 and b[0] == ACK

    def send_byte(self, b: int):
        self.ser.write(bytes([b]))
        self.ser.flush()

    def send_addr(self, addr: int):
        self.ser.write(bytes([(addr >> 24) & 0xFF, (addr >> 16) & 0xFF,
                              (addr >> 8) & 0xFF, addr & 0xFF]))
        self.ser.flush()
        self.send_byte(checksum(bytes([(addr >> 24) & 0xFF, (addr >> 16) & 0xFF,
                                       (addr >> 8) & 0xFF, addr & 0xFF])))

    # ---------------- 进 bootloader ----------------
    def enter_bootloader(self, wait_s: float = 0.0) -> bool:
        """对 DTR/RTS 的几组极性逐一尝试，能 sync 上就算成功。

        wait_s > 0 时改为「等手动进 bootloader」：不发 DTR/RTS，只持续发 0x7F
        探测，期间可以按住 BOOT0 点复位（或插上带一键下载电路的那路 USB）。
        """
        if wait_s > 0.0:
            print("[ISP] 等待手动进入 bootloader，最长 %.0f 秒..." % wait_s)
            print("[ISP] 操作：按住 BOOT0 -> 点一下 RESET -> 松开 BOOT0")
            deadline = time.time() + wait_s
            while time.time() < deadline:
                self.ser.reset_input_buffer()
                try:
                    self.send_byte(0x7F)
                except Exception:
                    time.sleep(0.2)
                    continue
                if self.wait_ack(0.5):
                    print("[ISP] bootloader 已同步")
                    return True
            return False

        combos = [
            # (rts, dtr_assert, dtr_release, 说明)
            (True, False, True, "RTS=1(BOOT0=1), DTR 低->高 复位"),
            (True, True, False, "RTS=1, DTR 高->低 复位"),
            (False, False, True, "RTS=0, DTR 低->高 复位"),
            (False, True, False, "RTS=0, DTR 高->低 复位"),
        ]
        for rts, d_low, d_high, desc in combos:
            try:
                self.ser.rts = rts
                self.ser.dtr = d_low
                time.sleep(0.12)
                self.ser.dtr = d_high
                time.sleep(0.25)
                self.ser.reset_input_buffer()
                self.send_byte(0x7F)
                if self.wait_ack(0.6):
                    print("[ISP] 进入 bootloader 成功：%s" % desc)
                    return True
            except Exception as exc:
                print("[ISP] 组合失败 (%s): %s" % (desc, exc))
        return False

    # ---------------- 命令 ----------------
    def get_id(self):
        self.send_byte(0x02)
        self.send_byte(0xFD)
        if not self.wait_ack(1.0):
            return None
        n = self.ser.read(1)
        if len(n) != 1:
            return None
        count = n[0] + 1
        pid_bytes = self.ser.read(count)
        self.wait_ack(1.0)
        if len(pid_bytes) != count:
            return None
        pid = int.from_bytes(pid_bytes, "big")
        return pid

    def get_version(self):
        """GET(0x01)：ACK -> N -> (版本 + N 个支持命令) -> ACK
        注意必须把 N+1 个字节读干净，否则残留字节会让后面所有 ACK 判定错位。"""
        self.send_byte(0x01)
        self.send_byte(0xFE)
        if not self.wait_ack(1.0):
            return None
        n = self.ser.read(1)
        if len(n) != 1:
            return None
        want = n[0] + 1
        data = b""
        old = self.ser.timeout
        self.ser.timeout = 0.5
        try:
            while len(data) < want:
                chunk = self.ser.read(want - len(data))
                if not chunk:
                    break
                data += chunk
        finally:
            self.ser.timeout = old
        self.wait_ack(0.5)
        # 无论读到多少，把残余全部丢掉，保证下一条命令从干净状态开始
        self.ser.reset_input_buffer()
        return (n[0], data)

    def mass_erase(self) -> bool:
        """扩展擦除 0x44。

        AN3155 的 0x44 是「整条命令发完才回一次 ACK」：
          0x44 0xBB -> ACK -> <N-1><data...><cks> -> ACK(擦完才有)
        全片擦除的 data 固定是 0xFF 0xFF，所以 N-1 = 0x01、cks = 0x01。
        （之前这里在 N-1 后面多等了一个 ACK，协议里根本没有，才一直失败。）
        """
        variants = [
            ("FF FF 00", bytes([0xFF, 0xFF, 0x00])),
            ("C1 01 FF FF 01", bytes([0x01, 0xFF, 0xFF, 0x01])),
            ("00 FF FF", bytes([0x00, 0xFF, 0xFF])),
        ]
        for desc, payload in variants:
            self.send_byte(0x44)
            self.send_byte(0xBB)
            if not self.wait_ack(1.0):
                self.ser.reset_input_buffer()
                continue
            self.ser.write(payload)
            self.ser.flush()
            # 全片擦除比较慢，ACK 给到 30s
            if self.wait_ack(30.0):
                print("[ISP] 全片擦除完成（%s）" % desc)
                return True
            self.ser.reset_input_buffer()

        print("[ISP] 全片擦除没 ACK，改成逐扇区擦 0~7")
        return self.erase_sectors(list(range(8)))

    def erase_sectors(self, sectors) -> bool:
        """逐扇区擦除：data = <扇区数-1:2字节><每个扇区号:2字节>"""
        self.send_byte(0x44)
        self.send_byte(0xBB)
        if not self.wait_ack(1.0):
            return False

        count = len(sectors)
        data = bytes([((count - 1) >> 8) & 0xFF, (count - 1) & 0xFF])
        for s in sectors:
            data += bytes([(s >> 8) & 0xFF, s & 0xFF])

        length = len(data) - 1
        self.ser.write(bytes([length]) + data)
        self.ser.flush()
        self.send_byte(checksum(bytes([length]) + data))
        if self.wait_ack(30.0):
            print("[ISP] 逐扇区擦除完成：%s" % sectors)
            return True
        return False

    def write_memory(self, addr: int, data: bytes, chunk: int = 256) -> bool:
        """按块下发。实测本板 bootloader 只在每条 0x31 命令后接受第一个数据块，
        第二个块一律 NACK，因此每个块都重新下发 0x31 0xCE + 地址，
        协议本身允许一条命令写 1~256 字节，这样写虽然慢一点但稳定。"""
        total = len(data)
        done = 0
        last = -1
        while done < total:
            block = data[done:done + chunk]
            n = len(block) - 1

            self.send_byte(0x31)
            self.send_byte(0xCE)
            if not self.wait_ack(1.0):
                print("[ISP] 写命令被拒 @0x%08X" % (addr + done))
                return False
            self.send_addr(addr + done)
            if not self.wait_ack(1.0):
                print("[ISP] 写地址被拒 @0x%08X" % (addr + done))
                return False

            self.ser.write(bytes([n]) + block)
            self.ser.flush()
            self.send_byte(checksum(bytes([n]) + block))
            if not self.wait_ack(2.0):
                print("[ISP] 写入失败 @0x%08X 回读字节=0x%02X" % (addr + done, self.last_byte & 0xFF))
                return False
            done += len(block)
            pct = done * 100 // total
            if pct // 10 != last // 10:
                print("[ISP] 写入 %3d%% (%d/%d)" % (pct, done, total))
                last = pct
        return True

    def read_memory(self, addr: int, length: int) -> bytes:
        self.send_byte(0x11)
        self.send_byte(0xEE)
        if not self.wait_ack(1.0):
            return b""
        self.send_addr(addr)
        if not self.wait_ack(1.0):
            return b""
        n = length - 1
        self.ser.write(bytes([n & 0xFF, (~n) & 0xFF]))
        self.ser.flush()
        if not self.wait_ack(1.0):
            return b""
        return self.ser.read(length)

    def go(self, addr: int = 0x08000000) -> bool:
        self.send_byte(0x21)
        self.send_byte(0xDE)
        if not self.wait_ack(1.0):
            return False
        self.send_addr(addr)
        return self.wait_ack(1.0)


def main() -> int:
    port = sys.argv[1] if len(sys.argv) > 1 else DEFAULT_PORT
    baud = int(sys.argv[2]) if len(sys.argv) > 2 else DEFAULT_BAUD
    do_erase = "--no-erase" not in sys.argv
    bin_path = DEFAULT_BIN
    if len(sys.argv) > 3 and sys.argv[3].endswith(".bin"):
        bin_path = sys.argv[3]

    if not os.path.isfile(bin_path):
        print("[ERR] 找不到固件: %s（先跑 Project/CMake/build_check.sh 并 fromelf 出 bin）" % bin_path)
        return 2

    data = open(bin_path, "rb").read()
    print("[ISP] port=%s baud=%d file=%s size=%d" % (port, baud, bin_path, len(data)))

    wait_port_s = 0.0
    wait_s = 0.0
    for i, a in enumerate(sys.argv):
        if a == "--wait-port" and i + 1 < len(sys.argv):
            wait_port_s = float(sys.argv[i + 1])
        elif a == "--wait-boot" and i + 1 < len(sys.argv):
            wait_s = float(sys.argv[i + 1])

    if wait_port_s > 0.0:
        if not wait_for_port(port, wait_port_s):
            print("[ERR] 等待 %.0f 秒仍未发现 %s" % (wait_port_s, port))
            return 1

    isp = Isp(port, baud)
    try:
        if not isp.enter_bootloader(wait_s):
            print("[ERR] 进不了 bootloader：检查 BOOT0/复位电路，或换一组 DTR/RTS 极性")
            return 1

        ver = isp.get_version()
        if ver:
            print("[ISP] bootloader GET: N=%d raw=%s" %
                  (ver[0], " ".join("0x%02X" % c for c in ver[1])))

        pid = isp.get_id()
        if pid is None:
            print("[ERR] 读不到芯片 ID")
            return 1
        print("[ISP] 芯片 ID 0x%04X -> %s" % (pid, KNOWN_PIDS.get(pid, "未知")))

        if do_erase:
            if not isp.mass_erase():
                print("[ERR] 擦除失败")
                return 1
        else:
            print("[ISP] --no-erase：跳过擦除")

        if not isp.write_memory(0x08000000, data):
            print("[ERR] 写入失败")
            return 1
        print("[ISP] 写入完成，共 %d 字节" % len(data))

        # 回读校验（最后一页抽验，读太慢）
        probe_len = 256
        check_addr = 0x08000000 + max(0, len(data) - probe_len)
        back = isp.read_memory(check_addr, probe_len)
        expect = data[len(data) - probe_len:]
        if back and back == expect:
            print("[ISP] 回读校验 OK @0x%08X" % check_addr)
        else:
            print("[ERR] 回读校验不一致 @0x%08X" % check_addr)
            return 1

        if not isp.go(0x08000000):
            print("[WARN] GO 未收到 ACK，改用复位启动")
    finally:
        isp.close()

    print("[ISP] 完成，请重新打开串口确认固件启动")
    return 0


if __name__ == "__main__":
    sys.exit(main())
