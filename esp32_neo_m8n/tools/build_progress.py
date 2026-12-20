#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
ESP32 固件编译进度显示（PlatformIO / espressif32）。

用法：
  双击 build_window.bat           -> 弹出独立黑窗口显示实时进度条
  双击 build.bat                  -> 在当前窗口运行
  python tools/build_progress.py   （无 TTY 时每 10% 打印一行，适合日志/CI）

显示内容：进度条 + 百分比 + 已用时 + 当前阶段（准备/编译/归档/链接/生成固件/完成）+ 已编译文件数。
完整日志同时写入 build.log；编译失败会列出错误行。
"""
import argparse
import os
import re
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
BUILD_DIR = ROOT / ".pio" / "build_gps" / "esp32dev"
LOG_PATH = ROOT / "build.log"
BAR_W = 26


def disp_len(s: str) -> int:
    return sum(2 if ord(c) > 127 else 1 for c in s)


def count_objects() -> int:
    try:
        return sum(1 for _ in BUILD_DIR.rglob("*.o"))
    except Exception:
        return 0


def count_outdated() -> int:
    """粗略估算本次需要重编的项目源文件数（src/ 下任一源码/头文件比 .o 新）。"""
    src = ROOT / "src"
    bsrc = BUILD_DIR / "src"
    if not src.exists() or not bsrc.exists():
        return 0
    files = [f for f in src.rglob("*") if f.suffix.lower() in (".c", ".cc", ".cpp", ".h", ".hpp")]
    if not files:
        return 0
    newest = max(f.stat().st_mtime for f in files)
    objs = list(bsrc.glob("*.o"))
    if not objs:
        return 0
    # 任一源文件更新都可能引起 main.cpp.o 重编；只按对象估算
    return sum(1 for o in objs if o.stat().st_mtime < newest)


class Progress:
    def __init__(self, tty: bool, denom: int):
        self.tty = tty
        self.denom = max(1, denom)
        self.compiled = 0
        self.pct = 0
        self.phase = "准备"
        self.detail = "扫描依赖 / 检查配置"
        self.t0 = time.time()
        self.last_draw = 0.0
        self.prev_w = 0
        self.last_mark = -1
        self.ram_line = ""
        self.flash_line = ""

    def elapsed(self) -> str:
        s = int(time.time() - self.t0)
        return "%02d:%02d" % (s // 60, s % 60)

    def line(self) -> str:
        f = int(BAR_W * self.pct / 100)
        bar = "[" + "#" * f + "." * (BAR_W - f) + "]"
        d = self.detail
        if disp_len(d) > 44:
            while d and disp_len(d) > 43:
                d = d[:-1]
            d += "~"
        return "%s %3d%%  %s  %s %d/%d  %s" % (bar, self.pct, self.elapsed(), self.phase, self.compiled, self.denom, d)

    def clear_line(self):
        if self.tty and self.prev_w:
            sys.stdout.write("\r" + " " * self.prev_w + "\r")
            sys.stdout.flush()
            self.prev_w = 0

    def show(self, force: bool = False):
        if self.tty:
            now = time.time()
            if not force and now - self.last_draw < 0.07:
                return
            self.last_draw = now
            s = "  " + self.line()
            w = disp_len(s)
            pad = max(0, self.prev_w - w)
            sys.stdout.write("\r" + s + " " * pad)
            sys.stdout.flush()
            self.prev_w = w
        else:
            mark = self.pct // 10
            if force or mark != self.last_mark:
                self.last_mark = mark
                print("  " + self.line(), flush=True)

    def emit(self, text: str):
        """在进度条上方打印一行普通消息（保存进度条位置）。"""
        if self.tty:
            self.clear_line()
            print(text, flush=True)
            self.show(True)
        else:
            print(text, flush=True)

    # ---- 解析 PlatformIO 输出 ----
    def feed(self, line: str):
        if line.startswith("Compiling "):
            self.phase = "编译"
            self.compiled += 1
            if self.compiled > self.denom:  # 估算偏小时自适应，避免显示 65/50
                self.denom = self.compiled
            self.detail = Path(line.split()[-1]).name
            self.pct = 5 + int(77 * min(1.0, self.compiled / self.denom))
            self.show()
            return "skip"
        if line.startswith("Archiving "):
            self.phase = "归档"
            self.detail = Path(line.split()[-1]).name
            self.show()  # 归档与编译交错进行，不改变百分比，避免进度回跳
            return "skip"
        if line.startswith("Linking "):
            self.phase = "链接"
            self.pct = max(self.pct, 86)
            self.detail = Path(line.split()[-1]).name
            self.show(True)
            return "skip"
        if line.startswith("Building in "):
            self.detail = "编译配置：" + line[len("Building in "):].strip()
            self.show(True)
            return "skip"
        if line.startswith("Building "):
            name = Path(line.split()[-1]).name
            if name.startswith("firmware."):
                self.phase = "生成固件"
                self.pct = max(self.pct, 93)
            else:
                # bootloader.bin / partitions.bin 等预处理产物，保持「准备」阶段
                self.phase = "准备"
            self.detail = name
            self.show(True)
            return "skip"
        if line.startswith("RAM:"):
            self.ram_line = line
            if self.pct >= 80:
                self.pct = max(self.pct, 96)
            self.show(True)
            return "skip"
        if line.startswith("Flash:"):
            self.flash_line = line
            self.show(True)
            return "skip"
        if line.startswith("Scanning dependencies"):
            self.detail = "扫描依赖"
            self.show(True)
            return "skip"
        if line.startswith("======================== [SUCCESS]"):
            self.phase = "完成"
            self.pct = 100
            self.detail = "固件生成成功"
            self.show(True)
            return "skip"
        if line.startswith("======================== [FAILED]"):
            self.phase = "失败"
            self.detail = "编译失败"
            self.show(True)
            return "skip"
        if "[embed_web]" in line:
            self.detail = "内嵌网页资源"
            self.show(True)
            return "skip"
        return "raw"


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--pause", action="store_true", help="结束后等待回车（双击 bat 用）")
    ap.add_argument("--env", default="esp32dev")
    ap.add_argument("--upload", action="store_true", help="编译并烧录（等同 -t upload）")
    args = ap.parse_args()

    tty = sys.stdout.isatty()
    try:
        sys.stdout.reconfigure(errors="replace")
    except Exception:
        pass

    total_obj = count_objects()
    outdated = count_outdated()
    if 1 <= outdated <= max(total_obj, 1):
        denom = outdated
        hint = "预计重编 %d 个文件（共 %d 个目标）" % (outdated, total_obj)
    elif total_obj > 0:
        denom = total_obj
        hint = "未发现改动：将做增量检查（如全量编译约 %d 个目标）" % denom
    else:
        denom = 100
        hint = "首次编译：全量编译约 %d 个目标" % denom

    print("=" * 74)
    print(" ESP32 GPS 固件编译  |  PlatformIO  |  env: %s" % args.env)
    print(" 工程: %s" % ROOT)
    print(" %s" % hint)
    print("=" * 74)
    print()

    prog = Progress(tty, denom)
    prog.show(True)

    cmd = [sys.executable, "-u", "-m", "platformio", "run", "-e", args.env]
    if args.upload:
        cmd += ["-t", "upload"]
    env = os.environ.copy()
    env["PYTHONIOENCODING"] = "utf-8"
    env["PYTHONUNBUFFERED"] = "1"

    errors = []
    t0 = time.time()
    exit_code = 1
    try:
        with open(LOG_PATH, "w", encoding="utf-8", errors="replace") as log:
            log.write("$ %s\n" % " ".join(cmd))
            proc = subprocess.Popen(
                cmd, cwd=str(ROOT), env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                text=True, encoding="utf-8", errors="replace", bufsize=1,
            )
            assert proc.stdout is not None
            for raw in proc.stdout:
                line = raw.rstrip("\r\n")
                log.write(line + "\n")
                log.flush()
                kind = prog.feed(line)
                if kind == "raw":
                    if line.strip():
                        if any(k in line for k in ("error:", "fatal error:", "undefined reference", "Error:", "ERROR:", "*** [")):
                            errors.append(line)
                            prog.emit("  ! " + line)
                        elif line.startswith(("warning:", "In file included", "collect2:", "make:", "scons:")):
                            prog.emit("  ! " + line)
                        elif "[SUCCESS]" not in line and "[FAILED]" not in line and line.strip("= "):
                            # 其它 platformio 提示行
                            pass
            exit_code = proc.wait()
    except KeyboardInterrupt:
        try:
            proc.terminate()
        except Exception:
            pass
        prog.clear_line()
        print("\n[中断] 用户取消编译")
        return 130

    took = time.time() - t0
    if exit_code == 0 and prog.pct < 80:
        # 没有需要重新编译的文件（增量检查直接通过）
        prog.pct = 100
        prog.phase = "完成"
        prog.detail = "已是最新，无需重新编译"
    if tty:
        prog.clear_line()
    else:
        prog.show(True)

    ok = exit_code == 0 and prog.pct >= 100 or exit_code == 0
    print()
    if exit_code == 0:
        print("=" * 74)
        print(" [成功] 固件编译完成，用时 %02d:%02d" % (int(took // 60), int(took % 60)))
        if prog.ram_line:
            print(" " + prog.ram_line.strip())
        if prog.flash_line:
            print(" " + prog.flash_line.strip())
        bins = sorted((BUILD_DIR).glob("firmware*.bin"), key=lambda p: p.stat().st_mtime)
        for b in bins[-2:]:
            st = b.stat()
            print(" 输出: %s  (%.0f KB, %s)" % (b, st.st_size / 1024.0, time.strftime("%H:%M:%S", time.localtime(st.st_mtime))))
        print(" 日志: %s" % LOG_PATH)
        print("=" * 74)
    else:
        print("=" * 74)
        print(" [失败] 固件编译失败（退出码 %s），用时 %02d:%02d" % (exit_code, int(took // 60), int(took % 60)))
        if errors:
            print(" 错误摘要:")
            for e in errors[:12]:
                print("   " + e.strip())
        print(" 完整日志: %s" % LOG_PATH)
        print("=" * 74)

    if args.pause:
        try:
            input("\n按回车键关闭窗口...")
        except Exception:
            pass
    return 0 if exit_code == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
