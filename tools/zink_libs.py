"""Mesa's Zink for the APK: the desktop OpenGL that OpenGL games draw with (runtime/graphics/gl).

Built in a repository of its own, https://github.com/K1rAQu/Machlator-Zink. One release of it is named here, with the
size and SHA-256 of its archive, so every APK holds the build that was tested. The archive is unpacked into .deps/zink
(ignored by git), and from there the libraries and their licences go into the APK.

    python tools/zink_libs.py             fetch and check the release named here
    python tools/zink_libs.py --update    name the newest release here, and fetch it
"""
from __future__ import annotations

import hashlib
import json
import os
import re
import shutil
import sys
import urllib.request
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DEPS = Path(os.environ.get("MACHLATOR_DEPS_DIR", ROOT / ".deps")).resolve() / "zink"
REPO = "K1rAQu/Machlator-Zink"

TAG = "mesa-26.3.2-r1"
SIZE = 4559723
SHA256 = "eaae9cfd1721627094fb7d9a73bb09af842fd10ed380b29e87fc704c49ac83fd"


def archive_name(tag: str) -> str:
    return f"machlator-zink-{tag}.zip"


def _open(url: str):
    return urllib.request.urlopen(urllib.request.Request(url, headers={"User-Agent": "machlator-build"}), timeout=120)


def _download(tag: str, to: Path) -> None:
    url = f"https://github.com/{REPO}/releases/download/{tag}/{archive_name(tag)}"
    print(f">> downloading {url}", flush=True)
    to.parent.mkdir(parents=True, exist_ok=True)
    tmp = to.with_suffix(".part")
    with _open(url) as r, open(tmp, "wb") as f:
        shutil.copyfileobj(r, f, 1 << 20)
    tmp.replace(to)


def _digest(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def from_folder(folder: Path) -> tuple[list[Path], list[Path]]:
    """(libraries, licence texts) of an unpacked release, or of a build made on this computer (--zink-dir)."""
    libs, texts = sorted(folder.glob("*.so")), sorted(folder.glob("Mesa-*.txt"))
    names = [p.name for p in libs]
    if len(names) != 2 or "libEGL_mesa.so" not in names or not any(n.startswith("libgallium-") for n in names) or not texts:
        raise SystemExit(f"zink_libs: {folder} does not hold libEGL_mesa.so, libgallium-*.so and the Mesa-*.txt licences")
    return libs, texts


def for_apk(download: bool = True) -> tuple[list[Path], list[Path]]:
    """(libraries, licence texts) of the release named here. Raises SystemExit when it cannot be had."""
    archive, folder = DEPS / archive_name(TAG), DEPS / TAG
    if not (archive.is_file() and archive.stat().st_size == SIZE and _digest(archive) == SHA256):
        if not download:
            raise SystemExit(f"zink_libs: {archive.name} is missing or differs, and downloading is off "
                             "(fetch it once: python tools/zink_libs.py)")
        _download(TAG, archive)
        if _digest(archive) != SHA256:
            archive.unlink()
            raise SystemExit(f"zink_libs: {archive.name} does not match its recorded SHA-256; nothing was kept")
    # Unpacked again each time: 19 MiB, and what lies in the folder is then the checked archive's.
    shutil.rmtree(folder, ignore_errors=True)
    folder.mkdir(parents=True)
    with zipfile.ZipFile(archive) as z:
        for name in z.namelist():
            if re.fullmatch(r"(lib[\w.-]+\.so|Mesa-[\w.-]+\.txt|zink\.json)", name):
                (folder / name).write_bytes(z.read(name))
    return from_folder(folder)


def newest() -> str:
    """The tag of the newest release."""
    with _open(f"https://api.github.com/repos/{REPO}/releases?per_page=100") as r:
        tags = [x["tag_name"] for x in json.load(r) if not x["draft"] and not x["prerelease"]]
    known = [(tuple(map(int, re.findall(r"\d+", t))), t) for t in tags if re.fullmatch(r"mesa-\d+\.\d+\.\d+-r\d+", t)]
    if not known:
        raise SystemExit(f"zink_libs: {REPO} has no release")
    return max(known)[1]


def update() -> None:
    tag = newest()
    if tag == TAG:
        print(f"{TAG} is the newest release already")
        return
    archive = DEPS / archive_name(tag)
    _download(tag, archive)
    me = Path(__file__)
    text = me.read_bytes().decode("utf-8")
    for name, value in (("TAG", f'"{tag}"'), ("SIZE", str(archive.stat().st_size)), ("SHA256", f'"{_digest(archive)}"')):
        text, n = re.subn(rf"(?m)^{name} = [^\r\n]*", lambda _m, v=value, k=name: f"{k} = {v}", text)
        assert n == 1, name
    me.write_bytes(text.encode("utf-8"))
    globals().update(TAG=tag, SIZE=archive.stat().st_size, SHA256=_digest(archive))
    print(f"{me.name} names {tag} now: build an APK, try an OpenGL game, then commit it")


if __name__ == "__main__":
    if "--update" in sys.argv[1:]:
        update()
    libs, _ = for_apk()
    print(f"{TAG}: {', '.join(p.name for p in libs)}, {sum(p.stat().st_size for p in libs) / (1 << 20):.1f} MiB, "
          "the archive matches its SHA-256")
