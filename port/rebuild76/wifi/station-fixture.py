"""Replay the patched Scion association path with a host-only radio."""
from pathlib import Path
import os, runpy, subprocess as sp, tarfile, tempfile
if not __debug__:
    raise SystemExit('Assertions required')
os.umask(0o077)
here=Path(__file__).resolve().parent
cfg=runpy.run_path(str(here/'build-ath11k.py'))
cache=cfg['root']/'work/wifi-refs'
archive=cache/'scion.tar.gz'
cfg['checked'](archive,cfg['files'][archive.name][1])
patch=here/'ath11k-t733.patch'
cfg['checked'](patch,(here/'ath11k-host/source.patch.sha256').read_text().strip())
with tempfile.TemporaryDirectory() as tmp:
    out=Path(tmp)
    src=out/'lx_80211.c'
    path='wifi/lx/src/'+src.name
    with tarfile.open(archive) as tar:
        src.write_bytes(tar.extractfile('scion-kernel-'+cfg['scion']+'/'+path).read())
    cfg['checked'](src,'96eff7bc65a5654fb7493a2dca9b3f388ba126c68f694a7473258a296814dd2f')
    start='--- a/'+path+'\n'
    part=patch.read_text().split(start,1)[1].split('\n--- a/',1)[0]
    sp.run(['patch','--batch','--silent','--fuzz=0',src],input=start+part+'\n',text=True,check=True)
    code=src.read_text()
    def function(name):
        at=code.index('\n'+name+'(')
        return code[code.rindex('\n',0,at)+1:code.index('\n}',at)+2]+'\n'
    records=code[code.index('#define HEARD_MOST'):code.index('/* A radio:')]
    records+=code[code.index('static const uint8_t wmm['):code.index('/* ---- what the radio hears')]
    (out/'records.h').write_text(records)
    (out/'station.h').write_text(''.join(function(name) for name in
        ('element','vendor_element','management','ethernet_received','request_elements',
         'protection','station_leave','station_join')))
    sp.run(['clang','-O1','-g','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
            '-fno-sanitize-recover=all','-I',out,'-I',cache/'headers/bsd',
            here/'StationFrameTest.c',here/'AthDiagnostics.c','-o',out/'station'],check=True)
    sp.run([out/'station'],check=True,timeout=10)
