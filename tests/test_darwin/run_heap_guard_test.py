"""Builds and runs test_heap_guard.cpp: the heap check (runtime/core/heap_guard.cpp) behind the linker's --wrap options.

Two programs. One of Linux's own compiler and libc, and one of the NDK's for an x86_64 Android, linked statically, which
runs on a plain Linux kernel: the phone's libc++, libc and, above all, its emulated thread_local, which allocates a
thread's variables with malloc. 0.4.99 passed the first and ran out of stack in the second way on the phone.

    python tests/test_darwin/run_heap_guard_test.py        (Windows: the programs run in WSL)
"""
from __future__ import annotations

import os
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import build_apk  # noqa: E402
import toolchain  # noqa: E402

SOURCES = [ROOT / "tests" / "test_darwin" / "test_heap_guard.cpp", ROOT / "runtime" / "core" / "heap_guard.cpp"]
WRAP = [f"-Wl,--wrap={f}" for f in build_apk.HEAP_GUARD_WRAP]
FLAGS = ["-std=c++20", "-O2", "-g", "-Wall", "-Wextra", "-fno-omit-frame-pointer", "-fno-builtin-malloc",
         "-fno-builtin-free", f"-I{ROOT / 'runtime'}"]


def linux(p: Path | str) -> str:
    s = str(p)
    return f"/mnt/{s[0].lower()}{s[2:]}".replace("\\", "/") if os.name == "nt" else s


def run(args: list[str], in_linux: bool) -> int:
    return subprocess.run((["wsl.exe", "-e"] if in_linux and os.name == "nt" else []) + args).returncode


def main() -> int:
    with tempfile.TemporaryDirectory() as tmp:
        host, phone = Path(tmp) / "host", Path(tmp) / "phone"
        flags = [f"-I{linux(ROOT / 'runtime')}" if f.startswith("-I") else f for f in FLAGS]
        print("== Linux's compiler and libc ==", flush=True)
        if run(["g++", *flags, "-DMLR_HEAP_GUARD_WRAP", *map(linux, SOURCES), "-static-libstdc++", "-static-libgcc",
                *WRAP, "-pthread", "-o", linux(host)], True):
            return 1
        failed = run([linux(host)], True) != 0 or run([linux(host), "thread"], True) != 0
        print("== The NDK's compiler, libc++ and libc (x86_64 Android, static) ==", flush=True)
        if run([str(toolchain.find().ndk_tool("clang++")), "--target=x86_64-linux-android34", *FLAGS, *map(str, SOURCES), "-static", *WRAP,
                "-o", str(phone)], False):
            return 1
        rc = run([linux(phone)], True) or run([linux(phone), "thread"], True)
        if rc:
            print(f"ended with {rc}" + (" (a crash)" if rc < 0 or rc > 128 else ""))
        failed = rc != 0 or failed
    print("heap check:", "FAILED" if failed else "OK")
    return 1 if failed else 0


if __name__ == "__main__":
    raise SystemExit(main())
