from pathlib import Path
from usb_source import cdc_source, with_return
import shutil, sys, os, secrets, subprocess as sp, tomllib
if not __debug__: raise SystemExit('assertions required')
here=Path(__file__).resolve().parent
dest=Path(sys.argv[1])
def replace(p,old,new):
    s=p.read_text()
    assert s.count(old)==1, old
    p.write_text(s.replace(old,new))
sp.run([sys.executable,here/'dt.py'],check=True)
for folder in ('drivers','package'):
    path=dest/folder
    assert not path.is_symlink()
    path.mkdir(exist_ok=True)
    for p in (Path('device')/folder).absolute().iterdir():
        if p.name not in ('NativeUsbDebug','NativeUfs','ShengPlatformPower.cpp') and not (path/p.name).exists():
            (path/p.name).symlink_to(p)
usb=dest/'drivers/NativeUsbDebug'
shutil.copytree('device/drivers/NativeUsbDebug',usb,dirs_exist_ok=True)
shutil.copyfile(here/'Return.h',usb/'Return.h')
secret=dest.parent/'return.key'
if not secret.exists():
    with secret.open('xb') as f: f.write(secrets.token_bytes(32))
key=secret.read_bytes()
assert len(key)==32 and not secret.stat().st_mode & 0o077
(usb/'ReturnSecret.h').write_text('static const uint8_t return_key[32] = {'+','.join(map(str,key))+'};\n')
c=usb/'native_usb_debug.c'
c.write_text(with_return(cdc_source('device', c.name)))
ring=usb/'native_usb_log.c'
ring.write_text(cdc_source('device',ring.name))
cpp=dest/'package/ShengPlatformPower.cpp'
shutil.copyfile('device/package/ShengPlatformPower.cpp',cpp)
replace(cpp,'int native_ufs_shutdown_complete(void) __attribute__((weak_import));','int native_ufs_shutdown_complete(void);')
replace(cpp,'orderly && native_ufs_shutdown_complete && !native_ufs_shutdown_complete()', 'orderly && !native_ufs_shutdown_complete()')
ufs=dest/'drivers/NativeUfs'
shutil.copytree('device/drivers/NativeUfs',ufs,dirs_exist_ok=True,ignore=shutil.ignore_patterns('.git'))
controller=ufs/'NativeUfs.cpp'
replace(controller,'#include <IOKit/IOService.h>', '''#include <IOKit/IOService.h>
#include <IOKit/IOMessage.h>
extern "C" int t733_return_commit(void);''')
replace(controller,'  int completed = native_ufs_shutdown ();','''  int completed = native_ufs_shutdown ();
  if (completed && native_ufs_shutdown_complete () && specifier == kIOMessageSystemWillRestart) {
    int status = t733_return_commit ();
    if (status) IOLog ("T733 RETURN SDAM status=%d\\n", status);
  }''')
shutil.copyfile('device/configs/gts7fewifi_defconfig',dest/'configs/gts7fewifi_defconfig')
shutil.copyfile('device/board.toml',dest/'board.toml')
needle='  { id = "xnu-dpu-off"'
entry='  { id = "xnu-wpss-probe", title = "T733 USB Recovery 02", type = "xnu", kernel_args = ["t733-usb-return=1"] },\n'
replace(dest/'board.toml',needle,entry+needle)
