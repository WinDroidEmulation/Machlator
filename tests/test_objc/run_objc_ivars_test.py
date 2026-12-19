#!/usr/bin/env python3
"""Builds and runs tests/test_objc/objc_ivars_test.cpp on this PC (through WSL on Windows): no phone and no game."""

from __future__ import annotations

import subprocess
import sys
from pathlib import Path, PureWindowsPath

ROOT = Path(__file__).resolve().parents[2]


def main() -> int:
    root = str(ROOT)
    shell = ["bash", "-c"]
    if sys.platform == "win32":
        w = PureWindowsPath(ROOT)
        root = "/mnt/" + w.drive[0].lower() + "/" + "/".join(w.parts[1:])
        shell = ["wsl", "-e", "bash", "-c"]
    out = "/tmp/mlr_objc_ivars_test"
    build = (f"g++ -std=c++20 -O1 -g -Wall -Wextra -fsanitize=address,undefined -I{root} "
             f"{root}/tests/test_objc/objc_ivars_test.cpp -o {out} && {out}")
    return subprocess.run([*shell, build]).returncode


if __name__ == "__main__":
    sys.exit(main())
