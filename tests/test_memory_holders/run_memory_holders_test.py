#!/usr/bin/env python3
"""The search for what holds an object (runtime/game/memory_holders.hpp). Runs in a static x86_64 Android executable on
Linux or in WSL; nothing goes to a phone."""

from __future__ import annotations

import os
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
TEST_DIR = Path(__file__).resolve().parent
WORK = ROOT / "work" / "memory_holders_test"
sys.path.insert(0, str(ROOT / "tools"))
import toolchain  # noqa: E402


def main() -> int:
    tc = toolchain.find()
    WORK.mkdir(parents=True, exist_ok=True)
    exe = WORK / "memory_holders_test"
    r = subprocess.run([str(c) for c in (
        tc.ndk_tool("clang++"), "--target=x86_64-linux-android34", "-std=c++20", "-O1", "-g", "-Wall", "-Wextra", "-static",
        "-I", ROOT / "runtime", TEST_DIR / "memory_holders_test.cpp", "-o", exe)])
    if r.returncode != 0:
        print("FAIL build")
        return 1
    p = exe.as_posix()
    cmd = ["wsl.exe", "-e", f"/mnt/{p[0].lower()}{p[2:]}"] if os.name == "nt" else [p]
    rc = subprocess.run(cmd, timeout=120).returncode
    print("Memory holders test:", "PASS" if rc == 0 else "FAIL")
    return 0 if rc == 0 else 1


if __name__ == "__main__":
    raise SystemExit(main())
