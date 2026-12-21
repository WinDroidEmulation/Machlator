#!/usr/bin/env python3
"""Paths a game has rebuilt from its home folder (darwin_errno_fs.cpp). Runs in a static x86_64 Android executable on Linux
or in WSL; nothing goes to a phone."""

from __future__ import annotations

import os
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
TEST_DIR = Path(__file__).resolve().parent
WORK = ROOT / "work" / "home_paths_test"
sys.path.insert(0, str(ROOT / "tools"))
import toolchain  # noqa: E402


def main() -> int:
    tc = toolchain.find()
    WORK.mkdir(parents=True, exist_ok=True)
    exe = WORK / "home_paths_test"
    rt = ROOT / "runtime"
    r = subprocess.run([str(c) for c in (
        tc.ndk_tool("clang++"), "--target=x86_64-linux-android34", "-std=c++20", "-O1", "-g", "-w", "-static",
        "-Wl,--unresolved-symbols=ignore-all", "-I", rt, TEST_DIR / "home_paths_test.cpp",
        rt / "darwin" / "darwin_errno_fs.cpp", "-o", exe)])
    if r.returncode != 0:
        print("FAIL build")
        return 1
    shell = ["wsl.exe", "-e"] if os.name == "nt" else []
    p = exe.as_posix()
    run = f"/mnt/{p[0].lower()}{p[2:]}" if shell else p
    folder = subprocess.run([*shell, "mktemp", "-d", "/dev/shm/mlr_home_paths_XXXXXX"], capture_output=True, text=True,
                            timeout=60, check=True).stdout.strip()
    try:
        rc = subprocess.run([*shell, run, folder], timeout=60).returncode
    finally:
        if folder.startswith("/dev/shm/mlr_home_paths_"):
            subprocess.run([*shell, "rm", "-rf", folder], timeout=60)
    print("Home paths test:", "PASS" if rc == 0 else "FAIL")
    return 0 if rc == 0 else 1


if __name__ == "__main__":
    raise SystemExit(main())
