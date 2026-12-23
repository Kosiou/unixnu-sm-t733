"""Build the ADC7 observer, gated acquisition and converter in a new output tree."""
import argparse
import json
import os
from pathlib import Path
import runpy
import subprocess
import sys
from types import SimpleNamespace

from adc_board import ROOT, header, summary, tables

HERE = Path(__file__).resolve().parent


def revision(directory):
    cmd = ['git', '-C', directory]
    if subprocess.check_output([*cmd, 'status', '--porcelain']):
        raise ValueError(f'Commit changes under {directory} before building')
    return subprocess.check_output([*cmd, 'rev-parse', 'HEAD'], text=True).strip()


def build(tree, output, spmi):
    tree = tree.resolve(strict=True)
    if 'ipados-17.7.11-21H461' not in tree.parts or not __debug__:
        raise ValueError('Expected the 21H461 XNU recipe and enabled assertions')
    spmi = spmi.resolve(strict=True)
    rev, bus = revision(HERE), revision(spmi)
    if bus != (HERE / 'SPMI.rev').read_text().strip():
        raise ValueError('Unexpected SPMI source')
    data = tables()
    recipe = tree / 'build/xnu/ios-obj/DEVELOPMENT_ARM64_BCM2837/iokit/DEVELOPMENT/IOPlatformExpert.cpo.json'
    record = json.loads(recipe.read_text().strip().rstrip(','))
    compile_source = runpy.run_path(str(ROOT / 'device/scripts/build-battery.py'))['compile_source']
    sys.path.insert(0, str(ROOT / 'core/scripts'))
    from unixnu.kernel import linux_env
    os.environ.update(linux_env(SimpleNamespace(tree=tree)))
    output = output.resolve()
    output.mkdir(mode=0o700, parents=True, exist_ok=False)
    (output / 'ADC7.rev').write_text(rev + '\n')
    (output / 'SPMI.rev').write_text(bus + '\n')
    (output / 'board.json').write_text(json.dumps(summary(data), indent=2) + '\n')
    (output / 'Adc7Inputs.inc').write_text(header(data))
    includes = [HERE, spmi, output, tree / '.cache/xnu-work/osfmk']
    objects = []
    for name in ('Adc7Observe', 'Adc7Sample', 'Adc7Curve'):
        obj = output / (name + '.o')
        compile_source(record, HERE / (name + '.cpp'), obj, includes, output)
        objects.append(obj)
    # The PMIC keys archive owns the single copy of NativeQcomSpmi.
    archive = output / 'libT733Adc7.a'
    subprocess.run(['llvm-ar', 'rcs', archive, *objects], check=True)
    return archive


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('tree', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--spmi', type=Path, default=ROOT / 'device/drivers/NativeQcomSpmi')
    args = parser.parse_args()
    print(build(args.tree, args.output, args.spmi))
