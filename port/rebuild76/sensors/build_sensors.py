"""Build the SM-T733 metadata reader using an existing iPadOS 21H461 XNU recipe."""
import argparse
import json
import os
from pathlib import Path
import runpy
import subprocess
import sys
from types import SimpleNamespace

from sensor_board import ROOT, report

HERE = Path(__file__).resolve().parent


def build(tree, output):
    if not __debug__:
        raise SystemExit('Assertions required for reservation checks')
    tree = tree.resolve(strict=True)
    if 'ipados-17.7.11-21H461' not in tree.parts:
        raise ValueError('Expected the 21H461 build tree')
    source = ['git', '-C', HERE]
    if subprocess.check_output([*source, 'status', '--porcelain']):
        raise ValueError('Commit the sensor sources before building')
    revision = subprocess.check_output([*source, 'rev-parse', 'HEAD'], text=True).strip()
    board = report()
    recipe = tree / 'build/xnu/ios-obj/DEVELOPMENT_ARM64_BCM2837/iokit/DEVELOPMENT/IOPlatformExpert.cpo.json'
    record = json.loads(recipe.read_text().strip().rstrip(','))
    compile_source = runpy.run_path(str(ROOT / 'device/scripts/build-battery.py'))['compile_source']
    sys.path.insert(0, str(ROOT / 'core/scripts'))
    from unixnu.kernel import linux_env
    os.environ.update(linux_env(SimpleNamespace(tree=tree)))
    output = output.resolve()
    output.mkdir(mode=0o700, parents=True, exist_ok=False)
    (output / 'SENSORS.rev').write_text(revision + '\n')
    (output / 'board.json').write_text(json.dumps(board, indent=2) + '\n')
    objects = []
    for stem in ('AdspSmem', 'AdspObserve', 'AdspImage'):
        obj = output / (stem + '.o')
        compile_source(record, HERE / (stem + '.cpp'), obj,
                       [HERE, tree / '.cache/xnu-work/osfmk'], output)
        objects.append(obj)
    archive = output / 'libT733AdspInfo.a'
    subprocess.run(['llvm-ar', 'rcs', archive, *objects], check=True)
    return archive


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('tree', type=Path)
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    print(build(args.tree, args.output))
