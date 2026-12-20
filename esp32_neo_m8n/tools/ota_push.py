#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""通过设备 Web OTA 接口推送固件：python tools/ota_push.py [IP] [--key gpsota]"""
import argparse
import http.client
import sys
import uuid
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
FW = ROOT / ".pio" / "build_gps" / "esp32dev" / "firmware.bin"


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("ip", nargs="?", default="10.0.0.101")
    ap.add_argument("--port", type=int, default=80)
    ap.add_argument("--key", default="gpsota")
    ap.add_argument("--file", default=str(FW))
    a = ap.parse_args()
    data = Path(a.file).read_bytes()
    boundary = "----gpsota" + uuid.uuid4().hex
    head = ("--%s\r\nContent-Disposition: form-data; name=\"firmware\"; "
            "filename=\"firmware.bin\"\r\nContent-Type: application/octet-stream\r\n\r\n" % boundary).encode()
    body = head + data + ("\r\n--%s--\r\n" % boundary).encode()
    print("推送 %s (%d 字节) -> http://%s/api/ota ..." % (Path(a.file).name, len(data), a.ip), flush=True)
    conn = http.client.HTTPConnection(a.ip, a.port, timeout=120)
    conn.request("POST", "/api/ota?key=" + a.key, body=body, headers={
        "Content-Type": "multipart/form-data; boundary=" + boundary,
        "Content-Length": str(len(body)),
    })
    r = conn.getresponse()
    print("HTTP %d %s" % (r.status, r.read().decode("utf-8", "replace")))
    conn.close()
    return 0 if r.status == 200 else 1


if __name__ == "__main__":
    sys.exit(main())
