#!/usr/bin/env python3
"""Pack a Windows single-file launcher: [launcher][backend][resources][footer].

Layout consumed by desktop/shell.c:
  footer (32 bytes): b"VEGLIAEMBEDDED!\\0" (16 bytes) + u64le backend_len + u64le resource_len
  resources: repeated [u32le name_len][name][u64le data_len][data]
"""
import os
import struct
import sys


def build_resource_pack(root: str) -> bytes:
    chunks = []
    for dirpath, dirnames, filenames in os.walk(root):
        dirnames.sort()
        for fn in sorted(filenames):
            full = os.path.join(dirpath, fn)
            rel = os.path.relpath(full, root).replace(os.sep, "/")
            if rel.endswith(".DS_Store") or "/._" in "/" + rel or rel.startswith("._"):
                continue
            name = rel.encode("utf-8")
            with open(full, "rb") as f:
                data = f.read()
            chunks.append(struct.pack("<I", len(name)))
            chunks.append(name)
            chunks.append(struct.pack("<Q", len(data)))
            chunks.append(data)
    return b"".join(chunks)


BACKEND_DIR_MAGIC = b"VEGLIAENTRIES!\x00\x00"


def main() -> int:
    if len(sys.argv) != 5:
        print("usage: pack-windows.py <launcher.exe> <backend.exe|backend-dir> <resources-dir> <out.exe>", file=sys.stderr)
        return 2
    launcher, backend_path, res_dir, out_path = sys.argv[1:]
    with open(launcher, "rb") as f:
        launcher_bytes = f.read()
    if os.path.isdir(backend_path):
        backend_bytes = BACKEND_DIR_MAGIC + build_resource_pack(backend_path)
    else:
        with open(backend_path, "rb") as f:
            backend_bytes = f.read()
    res = build_resource_pack(res_dir)
    magic = b"VEGLIAEMBEDDED!\x00"
    assert len(magic) == 16
    footer = magic + struct.pack("<QQ", len(backend_bytes), len(res))
    with open(out_path, "wb") as f:
        f.write(launcher_bytes)
        f.write(backend_bytes)
        f.write(res)
        f.write(footer)
    os.chmod(out_path, 0o755)
    print(f"[pack-windows] {out_path}: launcher={len(launcher_bytes)} backend={len(backend_bytes)} resources={len(res)}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
