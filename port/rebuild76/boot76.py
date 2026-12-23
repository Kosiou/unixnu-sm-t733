"""Materialize the original 76b BOOT in a caller-owned temporary directory."""
from pathlib import Path
import struct
import sys

ROOT = Path(__file__).resolve().parents[1]
SIZE = 96 * 1024 * 1024
PAGE = 4096


def aligned(n):
    return (n + PAGE - 1) // PAGE * PAGE


def materialize(path):
    payload = (ROOT / "inputs/76b/uefi/BootShim-FD.gz").read_bytes()
    with (ROOT / "inputs/T733XXS9DYF1/boot.img").open("rb") as src:
        header = bytearray(src.read(PAGE))
        if (len(header) != PAGE or header[:8] != b"ANDROID!" or
                struct.unpack_from("<I", header, 40)[0] != 3 or
                struct.unpack_from("<I", header, 20)[0] != 1580):
            raise ValueError("Expected T733 boot header v3")
        kernel, size = struct.unpack_from("<II", header, 8)
        offset = PAGE + aligned(kernel)
        if not kernel or not size or offset + size > SIZE:
            raise ValueError("Invalid ramdisk bounds")
        src.seek(offset)
        ramdisk = src.read(size)
    trailer = b"SEANDROIDENFORCE"
    if (len(ramdisk) != size or not payload.startswith(b"\x1f\x8b") or
            PAGE + aligned(len(payload)) + aligned(size) + len(trailer) > SIZE):
        raise ValueError("Invalid 76b BOOT inputs")
    struct.pack_into("<I", header, 8, len(payload))
    with path.open("xb") as image:
        image.write(header)
        for part in (payload, ramdisk):
            image.write(part)
            image.seek(aligned(image.tell()))
        image.write(trailer)
        image.truncate(SIZE)


if __name__ == "__main__":
    materialize(Path(sys.argv[1]))
