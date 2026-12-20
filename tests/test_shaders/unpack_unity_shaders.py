#!/usr/bin/env python3
"""Unpacks the Metal shaders of a Unity game (asset bundles and *.assets files) for the benches.

Usage: python -P -X utf8 tests/test_shaders/unpack_unity_shaders.py <out_dir> <bundle or assets file>...

Writes every different MSL source as <out_dir>/<shader name>__<n>.metal (a metallib as .metallib) and
<out_dir>/index.tsv: file, size, shader, how many programs of the game have this very source. The output goes to
tests/test_msl/run_msl_bench.py. Game shaders stay outside the repository (work/ is not in git).
Needs the lz4 module. A file without type trees (a player's *.assets) is read with the Shader type of a bundle given
in the same call: the engine's version is the same.
"""
import hashlib
import lzma
import re
import struct
import sys
from pathlib import Path

import lz4.block

# The type and field names every type tree shares, in the order of their offsets (each ends with a NUL).
COMMON = ("AABB AnimationClip AnimationCurve AnimationState Array Base BitField bitset bool char ColorRGBA Component "
          "data deque double dynamic_array FastPropertyName first float Font GameObject Generic~Mono GradientNEW GUID "
          "GUIStyle int list long~long map Matrix4x4f MdFour MonoBehaviour MonoScript m_ByteSize m_Curve "
          "m_EditorClassIdentifier m_EditorHideFlags m_Enabled m_ExtensionPtr m_GameObject m_Index m_IsArray m_IsStatic "
          "m_MetaFlag m_Name m_ObjectHideFlags m_PrefabInternal m_PrefabParentObject m_Script m_StaticEditorFlags "
          "m_Type m_Version Object pair PPtr<Component> PPtr<GameObject> PPtr<Material> PPtr<MonoBehaviour> "
          "PPtr<MonoScript> PPtr<Object> PPtr<Prefab> PPtr<Sprite> PPtr<TextAsset> PPtr<Texture> PPtr<Texture2D> "
          "PPtr<Transform> Prefab Quaternionf Rectf RectInt RectOffset second set short size SInt16 SInt32 SInt64 "
          "SInt8 staticvector string TextAsset TextMesh Texture Texture2D Transform TypelessData UInt16 UInt32 UInt64 "
          "UInt8 unsigned~int unsigned~long~long unsigned~short vector Vector2f Vector3f Vector4f "
          "m_ScriptingClassIdentifier Gradient Type* int2_storage int3_storage BoundsInt m_CorrespondingSourceObject "
          "m_PrefabInstance m_PrefabAsset FileSize Hash128 RenderingLayerMask")
COMMON_AT = {}
_at = 0
for _s in COMMON.split():
    COMMON_AT[_at] = _s.replace("~", " ")
    _at += len(_s) + 1

CLASS_SHADER = 48


class Reader:
    def __init__(self, data, pos=0, big=False):
        self.d, self.p, self.e = data, pos, ">" if big else "<"

    def get(self, fmt):
        v = struct.unpack_from(self.e + fmt, self.d, self.p)
        self.p += struct.calcsize(self.e + fmt)
        return v[0] if len(v) == 1 else v

    def cstr(self):
        end = self.d.index(b"\0", self.p)
        s = bytes(self.d[self.p:end]).decode("utf-8", "replace")
        self.p = end + 1
        return s

    def align(self, n=4, base=0):
        self.p += -(self.p - base) % n


def unpack(data, size, kind):
    if kind == 0:
        return bytes(data)
    if kind == 1:
        props, dic = data[0], struct.unpack_from("<I", data, 1)[0]
        lc = props % 9
        f = {"id": lzma.FILTER_LZMA1, "dict_size": dic, "lc": lc, "lp": props // 9 % 5, "pb": props // 45}
        return lzma.LZMADecompressor(lzma.FORMAT_RAW, filters=[f]).decompress(bytes(data[5:]), size)
    if kind in (2, 3):
        return lz4.block.decompress(bytes(data), uncompressed_size=size)
    raise ValueError(f"compression {kind}")


class Bundle:
    """The files of a UnityFS bundle; blocks are unpacked when something in them is read."""

    def __init__(self, path):
        self.f = open(path, "rb")
        r = Reader(self.f.read(512), 8, big=True)
        version = r.get("I")
        r.cstr(), r.cstr()
        _, csize, usize, flags = r.get("qIII")
        if version >= 7:
            r.align(16)
        if flags & 0x80:
            self.f.seek(-csize, 2)
            info_at, data_at = None, r.p
        else:
            self.f.seek(r.p)
            info_at, data_at = r.p, r.p + csize
        info = Reader(unpack(self.f.read(csize), usize, flags & 63), 16, big=True)
        if flags & 0x200:
            data_at += -data_at % 16
        self.blocks, at, out = [], data_at, 0
        for _ in range(info.get("i")):
            u, c, fl = info.get("IIH")
            self.blocks.append((out, u, at, c, fl & 63))
            at += c
            out += u
        self.files = []
        for _ in range(info.get("i")):
            off, size, _fl = info.get("qqI")
            self.files.append((info.cstr(), off, size))
        self.cache = {}

    def read(self, off, size):
        parts, end = [], off + size
        for i, (out, u, at, c, kind) in enumerate(self.blocks):
            if out + u <= off or out >= end:
                continue
            b = self.cache.get(i)
            if b is None:
                self.f.seek(at)
                b = unpack(self.f.read(c), u, kind)
                if len(self.cache) > 64:
                    self.cache.clear()
                self.cache[i] = b
            parts.append(b[max(0, off - out):min(u, end - out)])
        return b"".join(parts)


class Node:
    __slots__ = ("type", "name", "size", "array", "align", "level", "kids")


def type_tree(r):
    n, sbytes = r.get("ii")
    raw = [r.get("HBBIIiIIQ") for _ in range(n)]
    strings = r.d[r.p:r.p + sbytes]
    r.p += sbytes

    def name(o):
        if o & 0x80000000:
            return COMMON_AT.get(o & 0x7FFFFFFF, f"#{o & 0x7FFFFFFF}")
        return bytes(strings[o:strings.index(b"\0", o)]).decode()

    root, stack = None, []
    for _ver, level, tflags, t, nm, size, _idx, meta, _h in raw:
        x = Node()
        x.type, x.name, x.size, x.array, x.align, x.level, x.kids = name(t), name(nm), size, tflags & 1, meta & 0x4000, level, []
        del stack[level:]
        if stack:
            stack[-1].kids.append(x)
        else:
            root = x
        stack.append(x)
    return root


PLAIN = {"SInt8": "b", "UInt8": "B", "char": "B", "bool": "B", "SInt16": "h", "short": "h", "UInt16": "H",
         "unsigned short": "H", "SInt32": "i", "int": "i", "UInt32": "I", "unsigned int": "I", "Type*": "I",
         "SInt64": "q", "long long": "q", "UInt64": "Q", "unsigned long long": "Q", "FileSize": "Q", "float": "f",
         "double": "d"}


def value(r, node):
    if node.type == "string":
        n = r.get("i")
        v = bytes(r.d[r.p:r.p + n]).decode("utf-8", "replace")
        r.p += n
        r.align()
        return v
    if node.type == "TypelessData":
        n = r.get("i")
        v = bytes(r.d[r.p:r.p + n])
        r.p += n
        r.align()
        return v
    if node.type in PLAIN and not node.kids:
        v = r.get(PLAIN[node.type])
    elif node.array or node.type == "Array":
        n, item = r.get("i"), node.kids[1]
        if item.type in PLAIN and not item.kids and not item.align:
            f = PLAIN[item.type]
            w = struct.calcsize(f)
            if f == "B":
                v = bytes(r.d[r.p:r.p + n])
            else:
                v = list(struct.unpack_from(f"{r.e}{n}{f}", r.d, r.p))
            r.p += n * w
        else:
            v = [value(r, item) for _ in range(n)]
    elif len(node.kids) == 1 and node.kids[0].array:
        v = value(r, node.kids[0])
        if node.kids[0].align:
            r.align()
            return v
    else:
        v = {k.name: value(r, k) for k in node.kids}
    if node.align:
        r.align()
    return v


def objects(data, read, shader_type):
    """(type tree or None, bytes) of every Shader in a serialized file; `data`: its head, `read`: the rest of it."""
    r = Reader(data, 8, big=True)
    version = r.get("I")
    if not 19 <= version <= 30:
        raise ValueError(f"serialized file version {version}")
    r.p = 16
    little = not r.get("B")
    r.p += 3
    if version >= 22:
        meta, _size, data_at, _ = r.get("Iqqq")
        head = r.p
    else:
        raise ValueError("a serialized file from before Unity 2020")
    r = Reader(read(0, head + meta), head, big=not little)
    r.cstr()
    r.get("i")
    trees = r.get("B")
    types = []
    for _ in range(r.get("i")):
        cls, _stripped, script = r.get("iBh")
        if cls == 114:
            r.p += 16
        r.p += 16
        tree = None
        if trees:
            tree = type_tree(r)
            n_deps = r.get("i")
            r.p += 4 * n_deps
        types.append((cls, tree))
    out = []
    for _ in range(r.get("i")):
        r.align()
        _id, start, size, t = r.get("qqIi")
        if types[t][0] == CLASS_SHADER:
            out.append((types[t][1] or shader_type, data_at + start, size))
    return out, next((t for c, t in types if c == CLASS_SHADER and t), None)


def programs(sh):
    """The entries of a shader's blobs, unpacked: one per program and one per set of its parameters."""
    blob = sh["compressedBlob"]
    for plat, offs, clens, ulens in zip(sh["platforms"], sh["offsets"], sh["compressedLengths"], sh["decompressedLengths"]):
        segs = [unpack(blob[o:o + c], u, 2) for o, c, u in zip(offs, clens, ulens)]
        if not segs:
            continue
        n = struct.unpack_from("<i", segs[0])[0]
        for i in range(n):
            off, length, seg = struct.unpack_from("<iii", segs[0], 4 + 12 * i)
            yield plat, segs[seg][off:off + length]


def main():
    out = Path(sys.argv[1])
    out.mkdir(parents=True, exist_ok=True)
    files = []
    for p in sys.argv[2:]:
        with open(p, "rb") as f:
            magic = f.read(8)
        if magic.startswith(b"UnityFS"):
            b = Bundle(p)
            files += [(p, (lambda o, n, b=b, at=at: b.read(at + o, n))) for name, at, size in b.files
                      if not name.endswith((".resS", ".resource"))]
        else:
            data = Path(p).read_bytes()
            files.append((p, lambda o, n, d=data: d[o:o + n]))
    shader_type, found = None, []
    for p, read in files:
        try:
            objs, t = objects(read(0, 64), read, None)
        except (ValueError, IndexError, struct.error) as e:
            print(f"{Path(p).name}: {type(e).__name__}: {e}")
            continue
        shader_type = shader_type or t
        found.append((p, read, objs))
    seen, rows, plats = {}, [], {}
    for p, read, objs in found:
        good = 0
        for tree, at, size in objs:
            if not (tree or shader_type):
                continue
            try:
                sh = value(Reader(read(at, size)), tree or shader_type)
            except (ValueError, IndexError, struct.error, KeyError) as e:
                print(f"{Path(p).name}: a shader not read: {type(e).__name__}: {e}")
                continue
            name = sh["m_ParsedForm"]["m_Name"]
            good += 1
            for plat, data in programs(sh):
                plats[plat] = plats.get(plat, 0) + 1
                at_src, ext = data.find(b"#include <metal_stdlib>"), ".metal"
                if at_src < 0:
                    at_src, ext = data.find(b"MTLB"), ".metallib"
                if at_src < 0:
                    continue  # parameters
                # Unity's own #define lines may stand before the #include.
                if ext == ".metal":
                    while at_src > 0 and (32 <= data[at_src - 1] < 127 or data[at_src - 1] in b"\r\n\t"):
                        at_src -= 1
                    # The text ends without a NUL: cut at the first byte that is none, then after the last bracket.
                    end = next((i for i in range(at_src, len(data)) if data[i] < 32 and data[i] not in b"\r\n\t"
                                or data[i] > 126), len(data))
                    src = data[at_src:data.rfind(b"}", at_src, end) + 1] + b"\n"
                else:
                    src = data[at_src:]
                h = hashlib.sha256(src).hexdigest()
                if h in seen:
                    rows[seen[h]][3] += 1
                    continue
                seen[h] = len(rows)
                f = f"{re.sub(r'[^A-Za-z0-9]+', '_', name).strip('_')}__{len(rows):05d}{ext}"
                (out / f).write_bytes(src)
                rows.append([f, len(src), name, 1])
        print(f"{Path(p).name}: {good} of {len(objs)} shaders read")
    (out / "index.tsv").write_text("".join("\t".join(map(str, r)) + "\n" for r in rows), encoding="utf-8")
    print(f"{len(rows)} different sources of {sum(r[3] for r in rows)} programs, blobs by platform {plats}")


if __name__ == "__main__":
    main()
