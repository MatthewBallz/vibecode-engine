"""Explicit, hash-checked download. The regular build never calls this script."""
from hashlib import sha256
from pathlib import Path
import tarfile
from urllib.request import urlopen

dest = Path(__file__).resolve().parents[1] / ".deps"
dest.mkdir(exist_ok=True)


def fetch(name, url, digest):
    path = dest / name
    if path.exists() and sha256(path.read_bytes()).hexdigest() == digest:
        return path
    print("Downloading", name)
    with urlopen(url, timeout=120) as response:
        data = response.read()
    if sha256(data).hexdigest() != digest:
        raise SystemExit(f"SHA-256 mismatch: {name}")
    temp = path.with_suffix(".part")
    temp.write_bytes(data)
    temp.replace(path)
    return path


fetch("cgltf.h", "https://raw.githubusercontent.com/jkuhlmann/cgltf/v1.15/cgltf.h",
      "e378a21c084bf1f288bb799de827bb26906efb024255f1ecf1705ea13f11c6ec")
fetch("miniaudio.h", "https://raw.githubusercontent.com/mackron/miniaudio/0.11.23/miniaudio.h",
      "7e4f3f13c8fe66df2080ac3dd12a89193e3c2463cb7f067c798abd7331cd8ee6")
archive = fetch("imgui-1.92.5.tar.gz", "https://codeload.github.com/ocornut/imgui/tar.gz/refs/tags/v1.92.5",
      "0eb50fe9aeba1a51f96b5843c7f630a32ed2e9362d693c61b87e4fa870cf826d")
with tarfile.open(archive) as source:
    source.extractall(dest, filter="data")
