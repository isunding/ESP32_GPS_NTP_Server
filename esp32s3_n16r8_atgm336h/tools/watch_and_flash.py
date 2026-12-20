#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
持续监听串口：检测到 ESP32 进入下载模式后自动整片擦除并烧录固件。
用法：python tools/watch_and_flash.py [--port COM3] [--timeout 900]
"""
import argparse
import shutil
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
FLASH = ROOT / "tools" / "flash_all.py"


def find_esptool():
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


def probe(port: str) -> bool:
    """用 --before no-reset 探测芯片是否已在下载模式（不改动 DTR/RTS）。"""
    cmd = find_esptool() + ["--port", port, "--chip", "esp32s3",
                            "--before", "no-reset", "--after", "no-reset",
                            "--connect-attempts", "3", "chip-id"]
    try:
        r = subprocess.run(cmd, capture_output=True, text=True, timeout=25)
    except subprocess.TimeoutExpired:
        return False
    out = (r.stdout or "") + (r.stderr or "")
    # esptool v5 成功时输出 "Connected to ESP32 on COM3" / "Stub flasher ... running" / "MAC:"
    return r.returncode == 0 and any(k in out for k in ("Connected to", "Stub flasher", "MAC:"))


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", default="COM3")
    ap.add_argument("--baud", default="57600")
    ap.add_argument("--timeout", type=int, default=900)
    a = ap.parse_args()

    t0 = time.time()
    n = 0
    print("监听 %s，等待 ESP32 进入下载模式（%d 秒内）..." % (a.port, a.timeout), flush=True)
    print("请操作：按住 BOOT 不放 -> 短按一下 EN(RST) -> 松开 BOOT（或先断电再上电时按住 BOOT）", flush=True)
    while time.time() - t0 < a.timeout:
        n += 1
        if probe(a.port):
            print("\n[%s] 第 %d 次探测：检测到芯片处于下载模式！开始擦除并烧录..." % (time.strftime("%H:%M:%S"), n), flush=True)
            rc = subprocess.call([sys.executable, str(FLASH), "--port", a.port, "--baud", a.baud, "--manual"])
            return rc
        if n % 3 == 1:
            print("[%s] 第 %d 次探测：尚未进入下载模式，继续等待..." % (time.strftime("%H:%M:%S"), n), flush=True)
        time.sleep(1.0)
    print("超时：%d 秒内未检测到下载模式，请确认端口/按键后再运行本脚本。" % a.timeout, flush=True)
    return 2


if __name__ == "__main__":
    sys.exit(main())
