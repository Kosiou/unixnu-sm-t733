"""Read-only regression for these two 76b seeds plus 76b driver tests on a model disk."""
import hashlib
import importlib.util
from pathlib import Path
import shutil
import subprocess as sp
import sys
import tempfile

if not __debug__:
    sys.exit("Assertions required")
here = Path(__file__).resolve().parent
root = here.parents[2]
driver = root / 'device/drivers/NativeRamBlock'
base = root / 'rebuild76/data.dbr'
candidate = Path(sys.argv[1]) if len(sys.argv) == 2 else root / 'rebuild76/candidates/apfs-01/data.dbr'


def module(name, file):
    spec = importlib.util.spec_from_file_location(name, root / file)
    obj = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(obj)
    return obj


m = module('seed', 'linux-data/fajita/scripts/make-data-seed-linux.py')
packed = module('packed', 'core/drivers/DarwinBoot/Test/packed_ramdisk.py')
assert (root / 'device/.cache/inputs/data.dbr').samefile(base)
import runpy
pin = runpy.run_path(str(root/'pairing.py'))['pin']
assert hashlib.sha256(base.read_bytes()).hexdigest() == pin('data_seed')


def inspect(path, expected):
    logical, extents = packed.regions(path.read_bytes())
    assert logical == 96 << 30
    pages = {(off + i) // 4096: bytes(data[i:i+4096])
             for off, data in extents for i in range(0, len(data), 4096)}
    (bno,) = [n for n, page in pages.items() if page[32:36] == b'APSB' and m.checksum_ok(page)]
    vsb = pages[bno]
    extent = pages[m.u64(vsb, 144)]
    assert m.checksum_ok(extent) and m.u16(extent, 34) == 0
    records = m.variable_records(extent, 4096-m.INFO_SIZE)
    blocks = sum(m.u64(v, 0) & m.OBJ_ID_MASK for k, v in records)
    total, allocated, freed = [m.u64(vsb, offset) for offset in (88, 224, 232)]
    assert (total, blocks, allocated, freed) == (189, 173, expected, 0)
    omap = pages[m.u64(pages[m.u64(vsb, 128)], 48)]
    catalog = pages[m.omap_lookup(omap, m.u64(vsb, 136))]
    trees = [catalog, extent, omap, pages[m.u64(vsb, 152)]]
    assert all(m.checksum_ok(page) for page in trees)
    metadata = 1 + sum(m.u64(page, 4088) for page in trees)
    assert metadata == 16 and total == metadata + blocks
    print(path.parent.name, 'APSB', bno, 'unaccounted blocks', total - metadata - allocated + freed, flush=True)
    return bno, pages, packed.seed_identity(logical, extents)


bno, old, id_old = inspect(base, 0)
other, new, id_new = inspect(candidate, 173)
assert bno == other and id_old != id_new
assert old.keys() == new.keys() and [n for n in old if old[n] != new[n]] == [bno]
assert old[bno][8:224] == new[bno][8:224] and old[bno][232:] == new[bno][232:]
assert len(base.read_bytes()) == len(candidate.read_bytes())
print('PASS same pages except for APSB checksum and cumulative allocation', flush=True)

# Use the pinned production headers unchanged. Adapt host test cases in a scratch copy.
with tempfile.TemporaryDirectory() as work:
    tmp = Path(work)
    for path in driver.glob('*.h'):
        (tmp / path.name).symlink_to(path)
    tests = tmp / 'Test'
    shutil.copytree(driver / 'Test', tests)
    sp.run(['patch', '--fuzz=0', '--batch', '-p0', '-i', here / 'host-tests.patch'], cwd=tests, check=True)
    (tmp / 'CommonCrypto').mkdir()
    (tmp / 'CommonCrypto/CommonDigest.h').write_text("""#include <openssl/sha.h>
using CC_SHA256_CTX = SHA256_CTX;
using CC_LONG = unsigned int;
#define CC_SHA256_Init SHA256_Init
#define CC_SHA256_Update SHA256_Update
#define CC_SHA256_Final SHA256_Final
#define CC_SHA256 SHA256
""")
    for case in ['direct', 'persist', 'sparse', 'seeddisk', 'seed-identity']:
        exe = tmp / case
        sp.run(['g++', '-std=c++17', '-O2', '-Wno-deprecated-declarations', '-I', tmp,
                tests / (case + '.cpp'), '-lcrypto', '-o', exe], check=True)
        if case == 'seed-identity':
            for path, identity in [(base, id_old), (candidate, id_new)]:
                assert sp.check_output([exe, path], text=True).strip() == identity
            print('PASS both driver identities match the packer')
        else:
            sp.run([exe], check=True)
