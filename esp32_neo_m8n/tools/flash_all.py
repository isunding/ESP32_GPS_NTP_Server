#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
整片擦除（不备份）并分段烧录完整固件到 ESP32（默认 COM3）。

使用前先手动进入下载模式：
  按住 BOOT 键不放 → 短按一下 EN(RST) 键 → 松开 BOOT 键
然后运行本脚本（或双击 flash_all.bat）。

流程（实测稳定）：
  1. erase-flash        整片擦除，不备份旧固件
  2. write-flash 分段：bootloader(0x1000)+partitions(0x8000)+boot_app0(0xe000)
  3. write-flash     ：firmware(0x10000)，写完硬复位重启
全程 --before no-reset（本机自动复位无法拉起下载模式）。
"""
import argparse
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
BUILD = ROOT / ".pio" / "build_gps" / "esp32dev"
BOOT_APP0 = (Path.home() / ".platformio" / "packages" / "framework-arduinoespressif32"
             / "tools" / "partitions" / "boot_app0.bin")


def run(cmd):
    print("> " + " ".join(str(c) for c in cmd[2:]), flush=True)
    return subprocess.call(cmd)


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", default="COM3")
    ap.add_argument("--baud", default="115200")
    ap.add_argument("--pause", action="store_true")
    a = ap.parse_args()

    boot = BUILD / "bootloader.bin"
    part = BUILD / "partitions.bin"
    firm = BUILD / "firmware.bin"
    for p in (boot, part, BOOT_APP0, firm):
        if not p.exists():
            print("缺少镜像文件:", p)
            print("请先编译：python tools/build_progress.py  或双击 build_window.bat")
            return 1

    base = [sys.executable, "-m", "esptool", "--port", a.port, "--chip", "esp32",
            "--before", "no-reset"]
    common = ["--flash-mode", "dio", "--flash-freq", "40m", "--flash-size", "keep"]

    print("=" * 70)
    print(" 分段烧录：整片擦除（不备份旧固件）→ bootloader/分区表 → 固件 (%s)" % a.port)
    for tag, p in (("0x1000", boot), ("0x8000", part), ("0xe000", BOOT_APP0), ("0x10000", firm)):
        print("   %-8s <- %-16s (%.0f KB)" % (tag, p.name, p.stat().st_size / 1024.0))
    print("=" * 70)

    rc = run(base + ["--after", "no-reset", "erase-flash"])
    if rc == 0:
        rc = run(base + ["--after", "no-reset", "write-flash"] + common +
                 ["0x1000", str(boot), "0x8000", str(part), "0xe000", str(BOOT_APP0)])
    if rc == 0:
        rc = run(base + ["--baud", a.baud, "--after", "hard-reset", "write-flash"] + common +
                 ["0x10000", str(firm)])

    print()
    if rc == 0:
        print("[成功] 已整片擦除并分段烧录完成，设备已复位运行新固件。")
        print("串口日志可用：python -m platformio device monitor --port %s" % a.port)
    else:
        print("[失败] 烧录失败（退出码 %s）。请确认：" % rc)
        print("  1) 已按住 BOOT 不放 → 短按 EN(RST) → 松开 BOOT，再运行本脚本")
        print("  2) 端口正确（当前 %s，可用 --port 指定其他 COM 口）" % a.port)
        print("  3) 使用能传数据的 USB 线，并确认供电稳定")
    if a.pause:
        try:
            input("\n按回车键关闭窗口...")
        except Exception:
            pass
    return rc


if __name__ == "__main__":
    sys.exit(main())
