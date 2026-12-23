"""Run the production WPSS22/23 observer against an isolated, synthetic log directory."""
from contextlib import redirect_stdout
import io,os,runpy,sys,time
from pathlib import Path
from tempfile import TemporaryDirectory
from unittest.mock import patch
if not __debug__:raise SystemExit("requires assertions")
args=b't733-build=76b-wpss22 t733-usb-return=1 t733-wpss-probe=22\n'
route=b'T733 WPSS22 usb-routes=0\n'
desktop=b'disk1s1 mount-complete volume Data\nexec-success pid=27 name=SpringBoard\n'
with TemporaryDirectory() as tmp:
    root=Path(tmp)
    script=root/'rebuild76/wifi/observe03.py'
    script.parent.mkdir(parents=True)
    script.write_bytes(Path(__file__).with_name(script.name).read_bytes())
    stamp=root/'device/build/wpss22/verified'
    stamp.parent.mkdir(parents=True)
    stamp.touch()
    f=root/'logs/t733-console/t733-20261221T000000.000001Z.raw'
    f.parent.mkdir(parents=True)
    tag='wpss22'
    def observe(initial,*chunks,old=False,other=False):
        f.write_bytes(initial)
        if old:
            past=stamp.stat().st_mtime-30
            os.utime(f,(past,past))
        clock=[0]
        pieces=iter(chunks)
        def advance(dt):
            clock[0]+=dt
            with f.open('ab') as stream:stream.write(next(pieces,b''))
        name=f.name if not other else f.name.replace('1Z','0Z')
        with patch.object(time,'monotonic',lambda:clock[0]),patch.object(time,'sleep',advance),\
             patch.object(sys,'argv',[str(script),'7',tag,name]),redirect_stdout(io.StringIO()):
            try:runpy.run_path(str(script),run_name='__main__')
            except SystemExit as exc:return exc.code
            except ValueError:return 'invalid'
        raise AssertionError('no observer result')
    assert observe(args+route,desktop)==0
    assert observe(args+desktop,route[:-1],route[-1:])==0
    assert observe(route,desktop,args[:-2],args[-2:])==0
    valid=args+desktop+route
    assert observe(valid,old=True).startswith('Timed out')
    assert observe(valid,other=True)=='Capture session changed'
    for corruption in (route, b't733-usb-return=0',b'T733 WPSS21 done=1\n',b'write-error=1'):
        assert observe(valid+corruption)=='invalid'
    assert observe(args+route.replace(b'=0',b'=167'))=='invalid'
    assert observe(b'panic(cpu')==2
    assert observe(args+route,b'Data refused',desktop)==2
    for incomplete in (args+route,args+desktop,valid[:-1]):
        assert observe(incomplete).startswith('Timed out')
    tag='wpss23'
    stamp=root/'device/build'/tag/'verified'
    stamp.parent.mkdir(parents=True)
    stamp.touch()
    args=args.replace(b'22',b'23')
    marker=b'T733 WPSS23 bank-check=0 samples=3 cable=2\n'
    assert observe(args+desktop,marker[:-1],marker[-1:])==0
    assert observe(args+marker,desktop)==0
    for bad in (marker+route,marker*2,marker.replace(b'=0',b'=6'),marker.replace(b'=2',b'=4'),marker.replace(b'=3',b'=2')):
        assert observe(args+desktop+bad)=='invalid'
    tag='wpss24'
    stamp=root/'device/build'/tag/'verified'
    stamp.parent.mkdir(parents=True)
    stamp.touch()
    args=args.replace(b'23',b'24')
    old=marker
    marker=b'T733 WPSS24 survey=0 samples=3 classes=9 va64=1 cable=2\n'
    assert observe(args+desktop,marker[:-1],marker[-1:])==0
    assert observe(args+marker,desktop)==0
    for bad in (marker+old,marker*2,marker.replace(b'=0',b'=6'),marker.replace(b'=2',b'=-1'),marker.replace(b'=3',b'=2'),
                marker.replace(b'=9',b'=4096'),marker.replace(b'=9',b'=7'),marker.replace(b'=1 ',b'=8 ')):
        assert observe(args+desktop+bad)=='invalid'

    tag='wpss25'
    stamp=root/'device/build'/tag/'verified'
    stamp.parent.mkdir(parents=True)
    stamp.touch()
    args=args.replace(b'24',b'25')
    old=marker
    marker=b'T733 WPSS25 audit=0 samples=3 active=16 dpu=1 layout=262144 shape=5592402 cable=0\n'
    assert observe(args+desktop,marker[:-1],marker[-1:])==0
    assert observe(args+marker,desktop)==0
    for bad in (marker+old,marker*2,marker.replace(b'audit=0',b'audit=13'),marker.replace(b'active=16',b'active=8')):
        assert observe(args+desktop+bad)=='invalid'
    tag='wpss26'
    stamp=root/'device/build'/tag/'verified'
    stamp.parent.mkdir(parents=True)
    stamp.touch()
    args=args.replace(b'25',b'26')
    late=marker.replace(b'25',b'26')
    dpu=b'T733 DPU surface: ready CB4 test\n'
    dma=b'T733 WPSS26 dma=0\n'
    assert observe(args+desktop+dpu,late,dma[:-1],dma[-1:])==0
    assert observe(args+desktop+dpu,late,dma.replace(b'=0',b'=25'))=='invalid'
    assert observe(args+desktop+late,dma).startswith('Timed out')
    assert observe(args+desktop+dpu,late).startswith('Timed out')
    tag='wpss27'
    stamp=root/'device/build'/tag/'verified'
    stamp.parent.mkdir(parents=True)
    stamp.touch()
    args=args.replace(b'26',b'27')
    view=b'T733 WPSS27 format=0 samples=3 view=153 restored=1\n'
    assert observe(args+desktop+dpu,view[:-1],view[-1:])==0
    assert observe(args+desktop+dpu,view.replace(b'restored=1',b'restored=0'))=='invalid'
    assert observe(args+desktop+dpu,view.replace(b'format=0',b'format=35'))=='invalid'
    assert observe(args+desktop,view)=='invalid'
    tag='wpss28'
    stamp=root/'device/build'/tag/'verified'
    stamp.parent.mkdir(parents=True)
    stamp.touch()
    args=args.replace(b'27',b'28')
    audit=b'T733 WPSS28 audit=0 samples=3 active=16 dpu=1 layout=312076 shape=10066329 cable=0\n'
    result=b'T733 WPSS28 bank=0 detail=0\n'
    assert observe(args+desktop+dpu,audit,result[:-1],result[-1:])==0
    assert observe(args+dpu,audit,result,desktop)==0
    assert observe(args+desktop+dpu,audit).startswith('Timed out')
    for bad in (view,result*2,result.replace(b'bank=0',b'bank=14'),result.replace(b'detail=0',b'detail=1024')):
        assert observe(args+desktop+dpu,audit,bad)=='invalid'
    tag='wpss29'
    stamp=root/'device/build'/tag/'verified'
    stamp.parent.mkdir(parents=True)
    stamp.touch()
    args=args.replace(b'28',b'29')
    audit=b'T733 WPSS29 audit=0 samples=3 active=16 dpu=1 layout=312076 shape=10066329 cable=0\n'
    result=b'T733 WPSS29 bank=0 detail=0\n'
    assert observe(args+desktop+dpu,audit,result[:-1],result[-1:])==0
    assert observe(args+dpu,audit,result,desktop)==0
    assert observe(args+desktop+dpu,audit).startswith('Timed out')
    for bad in (view,result*2,result.replace(b'bank=0',b'bank=14'),result.replace(b'detail=0',b'detail=1024')):
        assert observe(args+desktop+dpu,audit,bad)=='invalid'
print('PASS isolated WPSS22 to WPSS29 observers with split and missing responses')
