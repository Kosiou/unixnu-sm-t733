"""Bind explicitly supplied private inputs and fetch the locked public Git dependencies."""
import os
import runpy
from pathlib import Path
import subprocess as sp
import tomllib

project = Path(__file__).resolve().parents[1]
port = project / 'port'
private = Path(os.environ['T733_INPUTS']).resolve(strict=True)
if private.is_relative_to(project):
    raise SystemExit('Choose an input directory outside the checkout')


def link(src, dst):
    src = src.resolve(strict=True)
    if dst.is_symlink() and dst.resolve() == src:
        return
    if dst.is_symlink() or dst.exists():
        raise SystemExit(f'Refusing to replace {dst.relative_to(project)}')
    dst.parent.mkdir(parents=True, exist_ok=True)
    dst.symlink_to(src)


def checkout(path, name, commit, recursive=True):
    url = 'https://github.com/Kosiou/unixnu-' + name + '.git'
    if not path.exists():
        sp.run(['git', 'init', '-q', path], check=True)
        sp.run(['git', '-C', path, 'remote', 'add', 'origin', url], check=True)
        flags = []
        if name == 'mu-silicium':
            # This target needs just one board memory map. For full UEFI use a full checkout.
            sp.run(['git', '-C', path, 'sparse-checkout', 'set', '--cone',
                    'Platforms/Samsung/gts7fewifiPkg/Library/MemoryMapLib'], check=True)
            sp.run(['git', '-C', path, 'config', 'remote.origin.promisor', 'true'], check=True)
            sp.run(['git', '-C', path, 'config', 'remote.origin.partialclonefilter', 'blob:none'], check=True)
            flags = ['--filter=blob:none']
        sp.run(['git', '-C', path, 'fetch', '--depth=1', *flags, 'origin', commit], check=True)
        sp.run(['git', '-C', path, 'checkout', '--detach', commit], check=True)
    git = ['git', '-C', path]
    if sp.check_output([*git, 'remote', 'get-url', 'origin'], text=True).strip() != url:
        raise SystemExit(f'Unexpected origin in {name}')
    if sp.check_output([*git, 'rev-parse', 'HEAD'], text=True).strip() != commit:
        raise SystemExit(f'Expected {name} at {commit}. Preserve local work and update the checkout.')
    if recursive:
        sp.run([*git, 'submodule', 'update', '--init', '--recursive', '--jobs', '4'], check=True)


for name, rev, folder in [('core', 'UniXNU', 'core'), ('mu-silicium', 'Mu-Silicium', 'uefi')]:
    checkout(port / folder, name, (project / f'support/{rev}.rev').read_text().strip(), folder == 'core')
soc = tomllib.loads((project / 'unixnu.lock').read_text())['source']['sm7325']['commit']
checkout(port / 'sm7325', 'sm7325-common', soc)
link(project, port / 'device')
link(private / 'local.toml', project / 'local.toml')
cache = project / '.cache'
for name in ('policies', 'kernelcache.decompressed', 'data.dbr', 'trust.bundle'):
    link(private / name, cache / 'inputs' / name)
link(cache / 'inputs', cache / 'firmware/t733-inputs')
link(private / 'vendor', cache / 'firmware/vendor')
for name in ('data.dbr', 'trust.bundle', 'system.addon'):
    link(private / name, port / 'rebuild76' / name)
link(private / 'dtbo.img', port / 'inputs/T733XXS9DYF1/dtbo.img')
link(private / 'dtb', port / 'uefi/.cache/device-vendor_boot/dtb')
link(private / 'radio/T733XXS9DYF1', port / 'rebuild76/wifi/T733XXS9DYF1')
link(private / 'radio/sensors', port / 'work/sensor-refs/vendor/etc/sensors')
# Keep adsp itself a real owner-only directory. Its loader rejects symlinks.
link(private / 'radio', port / 'work/sensor-refs/T733XXS9DYF1')
runpy.run_path(str(port / 'rebuild76/sensors/adsp_image.py'))['read_private']()
link(Path(os.environ.get('UNIXNU_TOOLCHAIN', private / 'toolchain')), port / 'toolchain')
if (private / 'local').is_dir():
    link(private / 'local', port / 'local')
archives = port / 'work/wifi-refs'
archives.mkdir(parents=True, exist_ok=True)
for name in ('linux-7.0.14.tar.xz', 'freebsd-15.1-src.txz', 'scion.tar.gz',
             *(f'headers/bsd/sys/hakios.{key}.h' for key in ('lx', 'qmi', 'sta', 'qrtr'))):
    src = private / 'archives' / name
    if src.is_file():
        link(src, archives / name)
(project / 'build').mkdir(exist_ok=True)
