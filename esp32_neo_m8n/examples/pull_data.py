#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
室内通过 Wi-Fi 从 ESP32 GPS 终端取数（仅用 Python 标准库，无需安装依赖）

用法示例：
  python examples/pull_data.py http://192.168.1.50              # 打印一次时间/定位/卫星
  python examples/pull_data.py http://192.168.1.50 --watch      # 每秒刷新
  python examples/pull_data.py http://192.168.1.50 --csv gps.csv --interval 5   # 定时落盘 CSV
  python examples/pull_data.py http://gps.local --raw /api/time # 直接看任意接口原始返回
"""
import argparse
import csv
import json
import sys
import time
import urllib.request

def get_json(base, path, timeout=5.0):
    url = base.rstrip("/") + path
    with urllib.request.urlopen(url, timeout=timeout) as r:
        return json.loads(r.read().decode("utf-8"))

def get_text(base, path, timeout=5.0):
    url = base.rstrip("/") + path
    with urllib.request.urlopen(url, timeout=timeout) as r:
        return r.read().decode("utf-8", "replace")

def show_once(base):
    t = get_json(base, "/api/time")
    p = get_json(base, "/api/position")
    s = get_json(base, "/api/sats")
    print("时间 :", t["iso"], "| 本地:", t["local"], "| 源:", t["src"], "| PPS:", t["pps"]["active"], "| 偏差: %.2f ms" % t["pps"]["errMs"])
    if p["valid"]:
        print("定位 : %.6f, %.6f | 海拔 %.1f m | 速度 %.1f km/h | 卫星 %d | HDOP %.2f | %s" % (
            p["lat"], p["lon"], p["alt"], p["speedKmh"], p["sats"], p["hdop"], p["fixText"]))
    else:
        print("定位 : 未定位（请把 GPS 模块放到室外开阔处）")
    print("卫星 : 在视 %d / 参与解算 %d -> %s" % (
        s["inView"], s["used"], " ".join("%s%02d(%ddB)" % (x["sys"], x["prn"], x["snr"]) for x in s["sats"][:8])))

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("base", help="设备地址，例如 http://192.168.1.50 或 http://gps.local")
    ap.add_argument("--watch", action="store_true", help="持续刷新")
    ap.add_argument("--interval", type=float, default=1.0, help="刷新/记录间隔秒，默认 1")
    ap.add_argument("--csv", help="把时间/定位写入 CSV 文件")
    ap.add_argument("--raw", help="请求任意接口并打印原始文本，例如 /api/status")
    args = ap.parse_args()

    if args.raw:
        print(get_text(args.base, args.raw))
        return

    f = None
    w = None
    if args.csv:
        f = open(args.csv, "a", newline="", encoding="utf-8")
        w = csv.writer(f)
        if f.tell() == 0:
            w.writerow(["pc_time", "unix", "iso", "src", "valid", "lat", "lon", "alt_m", "speed_kmh", "sats", "hdop"])

    while True:
        try:
            if not args.csv:
                show_once(args.base)
            else:
                t = get_json(args.base, "/api/time")
                p = get_json(args.base, "/api/position")
                w.writerow([time.strftime("%Y-%m-%d %H:%M:%S"), t["unix"], t["iso"], t["src"],
                            p["valid"], "%.7f" % p["lat"] if p["valid"] else "",
                            "%.7f" % p["lon"] if p["valid"] else "",
                            "%.1f" % p["alt"] if p["valid"] else "",
                            "%.1f" % p["speedKmh"] if p["valid"] else "",
                            p["sats"] if p["valid"] else "", "%.2f" % p["hdop"] if p["valid"] else ""])
                f.flush()
                print(time.strftime("%H:%M:%S"), t["iso"], "saved", flush=True)
        except Exception as e:
            print("请求失败:", e, file=sys.stderr)
        if not (args.watch or args.csv):
            break
        time.sleep(args.interval)

    if f:
        f.close()

if __name__ == "__main__":
    main()
