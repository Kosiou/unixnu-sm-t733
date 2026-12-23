"""Resolve the public T733 project and verify the assembled board before compiling."""
import json
from pathlib import Path
import subprocess as sp
import sys
import tomllib

ROOT = Path(__file__).resolve().parents[2]
DEVICE = ROOT.parent
LOCK = json.loads((DEVICE / 'support/patches-21H461.json').read_bytes())


def git(repo, *args):
    return sp.check_output(['git', '-C', repo, *args], text=True).strip()


def modules(repo, expected=None):
    rev = git(repo, 'rev-parse', 'HEAD')
    if expected and rev != expected:
        raise RuntimeError(f'Unexpected revision of {repo.name}')
    if git(repo, 'status', '--porcelain', '--ignore-submodules=none'):
        raise RuntimeError(f'Uncommitted changes under {repo.name}')
    pins = {}
    for row in git(repo, 'ls-tree', '-r', 'HEAD').splitlines():
        if row.startswith('160000 '):
            _, _, pin, path = row.split(None, 3)
            child = repo / path
            assert (child / '.git').exists(), path
            modules(child, pin)
            pins[path] = pin
    return pins


def soc_rev():
    feeds = tomllib.loads((DEVICE / 'feeds.toml').read_text())['source']
    rev, = (r['commit'] for r in feeds if (r['kind'], r['name']) == ('soc', 'sm7325'))
    assert rev == tomllib.loads((DEVICE / 'unixnu.lock').read_text())['source']['sm7325']['commit']
    return rev


def stage(out):
    if not __debug__:
        raise SystemExit('Assertions required')
    rev = git(DEVICE, 'rev-parse', 'HEAD')
    pins = modules(DEVICE)
    assert pins['drivers/NativeQcomSpmi'] == (ROOT / 'rebuild76/adc7/SPMI.rev').read_text().strip()
    base = (DEVICE / 'support/UniXNU.rev').read_text().strip()
    core = modules(ROOT / 'core', base)
    modules(ROOT / 'sm7325', soc_rev())
    # The radio build reads only the tracked UEFI memory map, never vendor submodules.
    mu = (DEVICE / 'support/Mu-Silicium.rev').read_text().strip()
    assert git(ROOT / 'uefi', 'rev-parse', 'HEAD') == mu
    assert not git(ROOT / 'uefi', 'status', '--porcelain', '--ignore-submodules=none')
    meta = dict(main=rev, core=base, uefi=mu, device=pins, core_modules=core,
                soc=soc_rev(), command='scripts/build-wpss.sh ' + out.name)
    with (out / 'logs/inputs.json').open('x') as f:
        json.dump(meta, f, indent=2)
    tag = 'build/' + out.name + '-' + rev
    if not git(DEVICE, 'tag', '-l', tag):
        git(DEVICE, 'tag', tag, rev)
    assert git(DEVICE, 'rev-parse', tag + '^{commit}') == rev


def resolved(out):
    if not __debug__:
        raise SystemExit('Assertions required')
    soc = ROOT / 'sm7325'
    board = out / 'board'
    status = json.loads(sp.check_output([sys.executable, '-B', ROOT / 'core/unixnu', 'status',
                                        '-D', board, '--out', out, '--local-module',
                                        'soc:sm7325=' + str(soc), '--json']))
    assert status['schema_version'] == 2 and Path(status['device']) == board
    chosen = {(m['kind'], m['name']): m for m in status['modules']}
    profile = chosen['soc', 'sm7325']
    assert profile['local'] and Path(profile['path']) == soc
    assert profile['revision'] == soc_rev()
    specs = {s['id']: s for s in status['components']}
    pins = json.loads((out / 'logs/inputs.json').read_text())['device']
    for path, rev in pins.items():
        name = Path(path).name
        mod = chosen[specs[name]['kind'], name]
        assert mod['origin'] == 'device' and mod['pin'] == specs[name]['revision'] == rev, name
        assert Path(mod['path']) == board / path, name
        if name == 'NativeUfs':
            assert not (board / path).is_symlink()
        else:
            assert (board / path).samefile(DEVICE / path) and mod['revision'] == rev, name
    planned = [Path(path).name for path in status['patch_order']]
    assert LOCK['patches'] == planned
    assert chosen['refer', 'xnu']['revision'] == LOCK['xnu_commit']
    report = dict(soc=profile['revision'], components=list(specs), patches=planned, device=pins)
    with (out / 'logs/resolution.json').open('x') as handle:
        json.dump(report, handle, indent=2)
    print(f"Selected {len(specs)} components and {len(planned)} patches")
