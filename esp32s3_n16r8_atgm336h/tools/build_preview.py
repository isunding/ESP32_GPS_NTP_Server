# -*- coding: utf-8 -*-
"""生成离线预览目录 web/preview/（演示数据，无网络依赖）。

将 web/pages/*.html、web/style.css、web/app.js 复制到 web/preview/ 并改写：
  - 根绝对路径 /style.css /app.js /position /sats ... -> 相对文件名 *.html
  - 注入 window.__DEMO__ = true; window.__NO_NET__ = true;（演示数据 + 不加载外网 Leaflet）
用法：python tools/build_preview.py    然后浏览器打开 web/preview/index.html
"""
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
WEB = ROOT / "web"
OUT = WEB / "preview"

PAGES = ["index", "position", "sats", "ntp", "map", "settings", "debug"]


def rewrite(html: str) -> str:
    html = html.replace('href="/style.css"', 'href="style.css"')
    html = html.replace('src="/app.js"', 'src="app.js"')
    html = html.replace('href="/"', 'href="index.html"')
    for p in PAGES[1:]:
        html = html.replace('href="/%s"' % p, 'href="%s.html"' % p)
    inject = '<script>window.__DEMO__ = true; window.__NO_NET__ = true;</script>\n<script src="app.js"></script>'
    html = html.replace('<script src="app.js"></script>', inject)
    return html


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    (OUT / "style.css").write_text((WEB / "style.css").read_text(encoding="utf-8"), encoding="utf-8")
    (OUT / "app.js").write_text((WEB / "app.js").read_text(encoding="utf-8"), encoding="utf-8")
    for p in PAGES:
        src = WEB / "pages" / (p + ".html")
        (OUT / (p + ".html")).write_text(rewrite(src.read_text(encoding="utf-8")), encoding="utf-8")
    print("web/preview/ generated:", ", ".join(p + ".html" for p in PAGES))


if __name__ == "__main__":
    main()
