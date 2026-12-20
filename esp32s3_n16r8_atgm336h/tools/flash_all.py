#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
整片擦除（不备份 demo / 旧固件）并分段烧录完整固件到 ESP32-S3 N16R8。

默认由 esptool 自动触发复位进入下载模式（DevKitC-1 板载 USB 转串口芯片 DTR/RTS 电路）；
若自动进入失败，可先手动进入下载模式：
  按住 BOOT 键不放 → 短按一下 EN(RST) 键 → 松开 BOOT 键
然后加 --manual 运行本脚本（或双击 flash_all.bat 时按提示操作）。

流程：
  1. erase-flash        整片擦除，不备份板载 demo / 旧固件 / NVS
  2. write-flash 分段：bootloader(0x0)+partitions(0x8000)+boot_app0(0xe000)   （ESP32-S3 bootloader 在 0x0）
  3. write-flash     ：firmware(0x10000)，写完硬复位重启
"""
import argparse
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
BUILD = ROOT / ".pio" / "build_gps" / "esp32s3"
BOOT_APP0 = (Path.home() / ".platformio" / "packages" / "framework-arduinoespressif32"
             / "tools" / "partitions" / "boot_app0.bin")


def find_esptool():
    """优先用 PlatformIO 自带的 esptool.exe，避免当前 python 未安装 esptool。"""
    exe = shutil.which("esptool") or shutil.which("esptool.exe")
    if exe:
        return [exe]
    pkg = Path.home() / ".platformio" / "packages"
    exe = pkg / "tool-esptool" / "esptool.exe"
    if exe.exists():
        return [str(exe)]
    for cand in sorted(pkg.glob("tool-esptool*/esptool.exe")):
        return [str(cand)]
    return [sys.executable, "-m", "esptool"]


def run(cmd):
    print("> " + " ".join(str(c) for c in cmd), flush=True)
    return subprocess.call(cmd)


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", default="COM3")
    ap.add_argument("--baud", default="460800")
    ap.add_argument("--manual", action="store_true", help="已手动进入下载模式（--before no-reset）")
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

    before = "no-reset" if a.manual else "default-reset"
    base = find_esptool() + ["--port", a.port, "--chip", "esp32s3",
                             "--before", before]
    # 与 PlatformIO 标准上传一致：保持镜像头中的 Flash 参数（DIO/80m/16MB），避免覆盖 image header 导致启动异常
    common = ["--flash-mode", "keep", "--flash-freq", "keep", "--flash-size", "keep"]

    print("=" * 70)
    print(" ESP32-S3 N16R8 分段烧录：整片擦除（不保留 demo）→ bootloader/分区表 → 固件 (%s)" % a.port)
    for tag, p in (("0x0", boot), ("0x8000", part), ("0xe000", BOOT_APP0), ("0x10000", firm)):
        print("   %-8s <- %-16s (%.0f KB)" % (tag, p.name, p.stat().st_size / 1024.0))
    print("=" * 70)

    rc = run(base + ["--after", "no-reset", "erase-flash"])
    if rc == 0:
        rc = run(base + ["--after", "no-reset", "write-flash"] + common +
                 ["0x0", str(boot), "0x8000", str(part), "0xe000", str(BOOT_APP0)])
    if rc == 0:
        rc = run(base + ["--baud", a.baud, "--after", "hard-reset", "write-flash"] + common +
                 ["0x10000", str(firm)])

    print()
    if rc == 0:
        print("[成功] 已整片擦除并分段烧录完成，设备已复位运行新固件。")
        print("串口日志可用：python -m platformio device monitor --port %s" % a.port)
    else:
        print("[失败] 烧录失败（退出码 %s）。请确认：" % rc)
        print("  1) 已手动进入下载模式：按住 BOOT → 短按 EN(RST) → 松开 BOOT，然后加 --manual 重试")
        print("  2) 端口正确（当前 %s，可用 --port 指定其他 COM 口）" % a.port)
        print("  3) 使用的是标有 UART/COM 的 Type-C 口，并使用能传数据的 USB 线")
    if a.pause:
        try:
            input("\n按回车键关闭窗口...")
        except Exception:
            pass
    return rc


if __name__ == "__main__":
    sys.exit(main())