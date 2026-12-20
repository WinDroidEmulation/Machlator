#!/usr/bin/env python3
"""Tests of how eON's fixed addresses are moved (runtime/engines/eon/eon_relocate.hpp) and of what is taken out of its
registry (eon_registry.hpp) on this PC (zig c++).

    python tests/test_eon/run_eon_test.py
    python tests/test_eon/run_eon_test.py <the game's program> <its eonJitArm64.cache>      (only read)
"""

from __future__ import annotations

import shutil
import struct
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
WORK = ROOT / "work" / "eon_test"


def arm64_slice(path: Path) -> tuple[Path, int, int]:
    """The arm64 part of the program as a file of its own, with the offset and size of its __text."""
    d = path.read_bytes()
    if struct.unpack(">I", d[:4])[0] == 0xCAFEBABE:
        for i in range(struct.unpack(">I", d[4:8])[0]):
            cpu, _, off, size, _ = struct.unpack(">5I", d[8 + 20 * i:28 + 20 * i])
            if cpu == 0x0100000C:
                d = d[off:off + size]
                break
        else:
            raise SystemExit("no arm64 part")
    at = 32
    for _ in range(struct.unpack_from("<I", d, 16)[0]):
        cmd, size = struct.unpack_from("<II", d, at)
        if cmd == 0x19:
            for s in range(struct.unpack_from("<I", d, at + 64)[0]):
                q = at + 72 + 80 * s
                if d[q:q + 16].rstrip(b"\0") == b"__text":
                    out = WORK / "arm64.bin"
                    out.write_bytes(d)
                    return out, struct.unpack_from("<I", d, q + 48)[0], struct.unpack_from("<Q", d, q + 40)[0]
        at += size
    raise SystemExit("no __text")


def main() -> int:
    zig = shutil.which("zig")
    if not zig:
        raise SystemExit("zig not found")
    WORK.mkdir(parents=True, exist_ok=True)
    reg = WORK / ("eon_registry_test.exe" if sys.platform == "win32" else "eon_registry_test")
    subprocess.run([zig, "c++", "-std=c++20", "-O2", "-Wall", "-Wextra", "-I", str(ROOT / "runtime"),
                    str(ROOT / "tests" / "test_eon" / "eon_registry_test.cpp"), "-o", str(reg)], check=True)
    if subprocess.run([str(reg)]).returncode:
        return 1
    exe = WORK / ("eon_relocate_test.exe" if sys.platform == "win32" else "eon_relocate_test")
    subprocess.run([zig, "c++", "-std=c++20", "-O2", "-Wall", "-Wextra", "-I", str(ROOT / "runtime"),
                    str(ROOT / "tests" / "test_eon" / "eon_relocate_test.cpp"), "-o", str(exe)], check=True)
    args: list[str] = []
    if len(sys.argv) >= 3:
        program, text_at, text_size = arm64_slice(Path(sys.argv[1]))
        args = [str(program), str(text_at), str(text_size), sys.argv[2]]
    return subprocess.run([str(exe), *args]).returncode


if __name__ == "__main__":
    raise SystemExit(main())
