"""Bounds of the SM-T733 stock split ADSP image. No firmware execution."""
from pathlib import Path
import struct


ROOT = Path(__file__).resolve().parents[2]
PRIVATE = ROOT / 'work/sensor-refs/T733XXS9DYF1/adsp'
MDT = 9348
BODY = 23372929
SPAN = 72 << 20
ELF = struct.Struct('<16sHHIIIIIHHHHHH')
PROGRAM = struct.Struct('<IIIIIIII')


def describe(mdt):
    if len(mdt) != MDT:
        raise ValueError('unexpected MDT size')
    h = ELF.unpack_from(mdt)
    if (h[0][:7] != b'\x7fELF\x01\x01\x01' or h[1:4] != (2, 164, 1)
            or h[5] != ELF.size or h[8:11] != (ELF.size, PROGRAM.size, 36)):
        raise ValueError('unexpected Hexagon ELF header')
    end = h[5] + h[9] * h[10]
    ph = list(PROGRAM.iter_unpack(mdt[h[5]:end]))
    if (ph[0][0] or ph[1][0] or ph[0][4] != end or ph[1][4] != MDT - end or
            (ph[1][6] >> 24) & 7 != 2):
        raise ValueError('unexpected metadata extents')
    origin = min(p[3] for p in ph[2:])
    extents, files = [], {}
    executable = False
    for i, (kind, _, _, start, length, size, flags, align) in enumerate(ph[2:], 2):
        off = start - origin
        if (kind != 1 or not flags & (1 << 27) or (flags >> 24) & 7 == 2 or length > size
                or not size or start + size > 1 << 32 or off + size > SPAN or align & (align-1)):
            raise ValueError('invalid relocatable segment')
        if flags & 1 and start <= h[4] < start + length:
            executable = True
        if length:
            files[f'adsp.b{i:02d}'] = length
        extents.append((off, off + size, length))
    ordered = sorted(extents)
    zeros = sum(stop - start - n for start, stop, n in extents)
    if (len(files) != 32 or sum(files.values()) != BODY or zeros != 51495199 or
            origin & 4095 or not executable or ordered[-1][1] != SPAN or
            any(a[1] > b[0] for a, b in zip(ordered, ordered[1:]))):
        raise ValueError('unrecognized ADSP reservation')
    return files, dict(mdt_bytes=MDT, headers=len(ph), segments=len(extents),
                       parts=len(files), initialized_bytes=BODY, zero_fill_bytes=zeros,
                       holes=SPAN-BODY-zeros, ordered=ordered == extents,
                       page_aligned=all(not (a & 4095) for a, _, _ in extents),
                       entry_offset=h[4]-origin, executable_entry=executable, span=SPAN)


def read_private(directory=PRIVATE):
    """Require regular private files and exactly the selected name and file lengths."""
    def read(name, size):
        p = directory / name
        if (not p.is_file() or p.is_symlink() or p.stat().st_size != size or
                p.stat().st_mode & 0o077 or p.stat().st_nlink != 1):
            raise ValueError('invalid private file')
        data = p.read_bytes()
        if len(data) != size:
            raise ValueError('short private file')
        return data

    if (directory.is_symlink() or not directory.is_dir() or directory.stat().st_mode & 0o077):
        raise ValueError('missing private input directory')
    mdt = read('adsp.mdt', MDT)
    files, facts = describe(mdt)
    if {p.name for p in directory.iterdir()} != {'adsp.mdt', *files}:
        raise ValueError('unexpected directory contents')
    return mdt + b''.join(read(name, size) for name, size in files.items()), facts


def stage(folder):
    """Put the original bytes only in the opt-in private board archive."""
    import subprocess
    data, layout = read_private()
    if (not layout['ordered'] or layout['entry_offset'] or
            layout['holes'] != 629344 or len(data) != MDT + BODY):
        raise ValueError('unsupported image geometry')
    with (folder / 'adsp.bin').open('xb') as output:
        output.write(data)
    with (folder / 'adsp.S').open('x') as source:
        # This XNU links accelerator calls directly to prelinked code.
        # Keep the 23 MB non-executable blob after __TEXT_EXEC. Growing
        # __TEXT instead moves the callers outside the arm64 BL range.
        source.write('.section __LASTDATA_CONST,__t733_adsp,regular\n.p2align 12\n'
                     '.globl _t733_adsp_stock\n_t733_adsp_stock:\n.incbin "adsp.bin"\n'
                     '.globl _t733_adsp_end\n_t733_adsp_end:\n.byte 0\n')
    subprocess.run(['clang', '--target=arm64-apple-ios17.0', '-c', 'adsp.S', '-o', 'adsp.o'],
                   cwd=folder, check=True)
    return folder / 'adsp.o'
