"""No Man's Sky's shader archive as the regression set "nms" (run_shader_regression.py).

    python -P -X utf8 tests/test_shaders/unpack_hgpak.py <NMSARC.Shaders.pak> [out dir]

The archive (GAMEDATA/MACOSBANKS/NMSARC.Shaders.pak of the Mac build) is an HGPAK: "HGPAK\\0\\0\\0", five u64 (version, files,
chunks, compressed, offset of the data), 32 bytes per file (offset, size, hash), the chunks' compressed sizes, then the
chunks, each LZ4 and starting on 16 bytes. The first file is the list of names. Every shader file holds one metallib behind
the game's own header. Written: <out>/nms_shaders.bin, the distinct metallibs one after the other, and
<out>/nms_names.json, the game files each of them is (the n-th list belongs to the n-th metallib).

The archive is a game file: work/ is not in git, and neither may anything made from it be. Needs the lz4 package.
"""
import hashlib
import json
import struct
import sys
from pathlib import Path

import lz4.block

ROOT = Path(__file__).resolve().parents[2]


def files(d: bytes):
    """(name, bytes) of every file of an HGPAK."""
    if d[:8] != b"HGPAK\0\0\0":
        sys.exit("not an HGPAK archive")
    _, count, chunks, compressed, start = struct.unpack_from("<5Q", d, 8)
    entries = [struct.unpack_from("<2Q", d, 0x40 + i * 32) for i in range(count)]
    if compressed:
        end = max(at + size for at, size in entries) - start
        chunk = 0x20000 if end > chunks * 0x10000 else 0x10000  # the version number does not tell which
        sizes = struct.unpack_from(f"<{chunks}Q", d, 0x30 + count * 32)
        at, parts = start, []
        for size in sizes:
            c = d[at:at + size]
            parts.append(c if size == chunk else lz4.block.decompress(c, uncompressed_size=chunk))
            at += (size + 15) & ~15
        data = b"".join(parts)
    else:
        data = d[start:]
    at, size = entries[0]
    names = [n.decode("utf-8", "replace") for n in data[at - start:at - start + size].replace(b"\r\n", b"\n").split(b"\n") if n]
    for (at, size), name in zip(entries[1:], names):
        b = data[at - start:at - start + size]
        if len(b) != size:
            sys.exit(f"{name}: {len(b)} of {size} bytes")
        yield name, b


def main() -> None:
    if len(sys.argv) not in (2, 3):
        sys.exit(__doc__)
    out = Path(sys.argv[2]) if len(sys.argv) == 3 else ROOT / "work" / "shader_sets" / "nms"
    out.mkdir(parents=True, exist_ok=True)
    index, names, libs, without = {}, [], [], 0
    for name, b in sorted((n.replace("\\", "/").rsplit("/", 1)[-1], b) for n, b in files(Path(sys.argv[1]).read_bytes())):
        at = b.find(b"MTLB")
        if at < 0:
            without += 1
            continue
        size = struct.unpack_from("<Q", b, at + 16)[0]
        lib = b[at:at + size]
        if len(lib) != size:
            sys.exit(f"{name}: the metallib is cut short")
        key = hashlib.sha1(lib).digest()
        if key not in index:
            index[key] = len(names)
            names.append([])
            libs.append(lib)
        names[index[key]].append(name)
    (out / "nms_shaders.bin").write_bytes(b"".join(libs))
    (out / "nms_names.json").write_text(json.dumps(names), encoding="utf-8")
    print(f"{len(libs)} distinct metallibs of {sum(map(len, names))} files, {without} files without one -> {out}")


if __name__ == "__main__":
    main()
