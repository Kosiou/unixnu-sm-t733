"""Last board archive recipe. Reuse this bootstrap pass's headers and compile records."""
import os
from pathlib import Path
import subprocess as sp
import sys

if not __debug__:
    raise SystemExit('Assertions required')
tree = Path.cwd()
out = Path(os.environ['UNIXNU_DEVICE']).resolve().parent
root = Path(os.environ['T733_HOME']).resolve()
assert tree == Path(os.environ['T733_RESOLVED_TREE']).resolve()
assert tree.is_relative_to(out) and out.parent == (root / 'device/build').resolve()
wifi = root / 'rebuild76/wifi'
sys.path.insert(0, str(wifi))
import radio_build as board

env = os.environ.copy()
env.pop('CCC_OVERRIDE_OPTIONS', None)
env['PATH'] = env['T733_HOST_PATH']
sp.run([sys.executable, '-B', wifi / 'build-ath11k.py', root / 'work/wifi-refs'],
       cwd=root, env=env, check=True)
sp.run([sys.executable, '-B', wifi / 'build-bridge.py', out.name], cwd=root, env=env, check=True)
os.chdir(root)
os.environ.update(env)
os.environ.pop('CCC_OVERRIDE_OPTIONS', None)
libraries = board.archives(out, out.name)
for build in (board.pen_archive, board.sensor_archive, board.adc_archive):
    libraries.append('-Wl,-force_load,' + str(build(out)))
assert libraries == board.archive_flags(out)
