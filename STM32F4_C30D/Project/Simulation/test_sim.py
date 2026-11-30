import os
import subprocess

HERE = os.path.dirname(os.path.abspath(__file__))
SIM = os.path.join(HERE, "sim.exe")

cases = [
    ("ping", "x", 0, "pong\r\n", "", "成功命令只写 stdout"),
    ("bad", "xyz", 1, "", "错误: 未知命令 'xyz'\r\n  - 使用 'list' 列出可用命令\r\n", "错误命令只写 stderr"),
    ("mix", "x", 1, "结果=42\r\n", "拒绝：安全闸未开放\r\n", "混合输出严格分流"),
    ("long", "abc", 0, None, "", "stdout 截断到 511 字节"),
    ("errlong", "abc", 1, "", None, "stderr 截断到 255 字节"),
    ("multi", "x", 0, "第一轮\r\n第二轮\r\n", "错误一\r\n错误二\r\n", "两轮之间缓冲清零"),
]

failed = 0
for cmd, arg, want_rc, want_out, want_err, name in cases:
    p = subprocess.run([SIM, cmd, arg], stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    out = p.stdout.decode("gbk", "replace")
    err = p.stderr.decode("gbk", "replace")
    if p.returncode != want_rc:
        print("FAIL", name, "rc", p.returncode, want_rc); failed += 1; continue
    if want_out is not None and out != want_out:
        print("FAIL", name, "stdout", repr(out[:80])); failed += 1; continue
    if want_out is None and len(p.stdout) != 511:
        print("FAIL", name, "stdout len", len(p.stdout)); failed += 1; continue
    if want_err is not None and err != want_err:
        print("FAIL", name, "stderr", repr(err[:80])); failed += 1; continue
    if want_err is None and len(p.stderr) != 255:
        print("FAIL", name, "stderr len", len(p.stderr)); failed += 1; continue
    print("PASS", name)

print("failed:", failed)
raise SystemExit(1 if failed else 0)
