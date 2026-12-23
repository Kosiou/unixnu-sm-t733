"""Exercise the freestanding WPSS layout reader on stock firmware. No device access."""
import ctypes as c
from pathlib import Path
import struct
import subprocess as sp
import tempfile
from board import report

if not __debug__:
    raise SystemExit('Assertions required')
here = Path(__file__).resolve().parent
vendor = here / 'T733XXS9DYF1'
sp.run(['sha256sum', '--strict', '--quiet', '-c', 'SHA256SUMS'], cwd=vendor, check=True)
reg = report()['reservations']['pil_wpss_mem']
base, size = (int(reg[key], 16) for key in ('base', 'size'))
fw = vendor / 'firmware'
mdt = (fw / 'wpss.mdt').read_bytes()
parts = [(fw / f'wpss.b{i:02d}').read_bytes() for i in range(8)]
assert mdt == parts[0] + parts[1]
lengths = list(map(len, parts))
src = here / 'WpssLayout.cpp'
with tempfile.TemporaryDirectory() as tmp:
    obj = Path(tmp) / 'layout.o'
    lib = Path(tmp) / 'layout.so'
    opts = ['clang++', '-std=c++17', '-Wall', '-Wextra', '-Werror', '-ffreestanding',
            '-fno-exceptions', '-fno-rtti', '-fno-stack-protector', '-O2']
    sp.run(opts + ['--target=arm64-apple-darwin', '-c', src, '-o', obj], check=True)
    assert not sp.check_output(['llvm-nm', '-u', obj]).strip()
    sp.run(opts + ['-fPIC', '-shared', src, here / 'StageFirmware.cpp', '-o', lib], check=True)
    parse = c.CDLL(str(lib)).t733WpssLayout
    u = c.c_uint32
    parse.argtypes = [c.c_char_p, u, c.POINTER(u), u, u, c.POINTER(u)]
    parse.restype = c.c_bool
    out = (u * 21)()

    def valid(blob=mdt, sizes=lengths, span=size):
        return parse(blob, len(blob), (u * 8)(*sizes), base, span, out)

    assert valid()
    assert list(out[1::3]) == lengths[2:] + [0]
    print(f'PASS arm64 Darwin compile, 7 segments, {sum(out[1::3])} file bytes, end {base+out[-3]+out[-1]:#x}')
    stage = c.CDLL(str(lib)).wpssScratchImage
    stage.argtypes = [c.c_char_p,u,c.POINTER(c.c_char_p),c.POINTER(u),c.c_void_p,u]
    stage.restype = c.c_bool
    buf = c.create_string_buffer(size+2)
    c.memset(buf,0x5a,size+2)
    def assemble(files, span=size):
        return stage(mdt,len(mdt),(c.c_char_p*8)(*files),(u*8)(*lengths),c.byref(buf,1),span)
    assert not assemble(parts,size-1)
    assert not assemble(parts[:7]+[None])
    assert not assemble([bytes(lengths[0])]+parts[1:])
    assert buf.raw == bytes([0x5a])*(size+2)
    assert assemble(parts)
    expected=bytearray(size)
    for index,blob in enumerate(parts[2:]):
        ph=52+(index+2)*32
        address=struct.unpack_from('<I',mdt,ph+12)[0]-struct.unpack_from('<I',mdt,24)[0]
        expected[address:address+len(blob)]=blob
    assert buf.raw[1:-1]==expected and buf[0]==buf[-1]==b'Z'
    print('PASS 25 MiB stock WPSS scratch image, full data/zero-fill and guard bytes')
    del buf, expected
    assert not valid(mdt[:-1]) and not valid(mdt[:51]) and not valid(span=size-1)
    for i in range(8):
        bad = lengths.copy()
        bad[i] += 1
        assert not valid(sizes=bad)
    for pos, value in [(0, 0), (28, 0), (44, 10), (52+3*32+12, base),
                       (52+4*32+20, 1), (52+8*32+20, 0xffffffff), (52+2*32+24, 0)]:
        bad = bytearray(mdt)
        struct.pack_into('<I', bad, pos, value)
        assert not valid(bytes(bad))
    print('PASS 18 malformed input and size checks')
    peer = here / 'WpssPeer.cpp'
    sp.run(opts + ['--target=arm64-apple-darwin', '-c', peer, '-o', obj], check=True)
    assert not sp.check_output(['llvm-nm', '-u', obj]).strip()
    test = Path(tmp) / 'peer-test'
    sp.run(['clang++', '-std=c++17', '-Wall', '-Wextra', '-Werror', '-O2',
            peer, here / 'PeerTest.cpp', '-o', test], check=True)
    sp.run([test], check=True)
    print('PASS arm64 Darwin compile and synthetic WPSS inbound SMP2P snapshots')
    smem = here / 'Smem.cpp'
    test = Path(tmp) / 'smem-test'
    sp.run(['clang++', '-std=c++17', '-Wall', '-Wextra', '-Werror', '-O1',
            '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
            smem, peer, here / 'SmemTest.cpp', '-o', test], check=True)
    sp.run([test], check=True)
    print('PASS SMEM private partition, cached/uncached items, peer states and GLINK wraparound')
    outbound = here / 'Outbound.cpp'
    sp.run(opts + ['--target=arm64-apple-darwin', '-c', outbound, '-o', obj], check=True)
    test = Path(tmp) / 'outbound-test'
    sp.run(['clang++', '-std=c++17', '-Wall', '-Wextra', '-Werror', '-O1',
            '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
            smem, peer, outbound, here / 'OutboundTest.cpp', '-o', test], check=True)
    sp.run([test], check=True)
    print('PASS offline WPSS01 geometry, AP item 616, preservation of existing GLINK records')
    test = Path(tmp) / 'link-test'
    sp.run(['clang++', '-std=c++17', '-Wall', '-Wextra', '-Werror', '-O1',
            '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
            smem, peer, outbound, here / 'Link.cpp', here / 'Resources.cpp',
            here / 'LinkTest.cpp', '-o', test],check=True)
    sp.run([test],check=True)
    print('PASS TCSR contention, partition aliases, item publication, IPCC routing and ARC selectors')
    test = Path(tmp) / 'power-test'
    sp.run(['clang++', '-std=c++17', '-Wall', '-Wextra', '-Werror', '-O1',
            '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
            here / 'Power.cpp', here / 'PowerTest.cpp', '-o', test],check=True)
    sp.run([test],check=True)
    print('PASS 11 power/PAS paths, mailbox and TCS mocks, 2 WPSS04 phase=9 replays')
    test=Path(tmp)/'gpu-control-test'
    sp.run(['clang++','-std=c++17','-Wall','-Wextra','-Werror','-O1',
            '-fsanitize=address,undefined','-fno-sanitize-recover=all','-I',tmp,
            here/'GpuControlTest.cpp','-o',test],check=True)
    sp.run([test],check=True)
    print('PASS WPSS04 IOKit mock, 9 request paths and 252 GPU/ZAP state combinations')
    for name in ('GpuControlTest','RscTest'):
        test=Path(tmp)/name
        sp.run(['clang++','-DWPSS_VERSION=5','-std=c++17','-Wall','-Wextra','-Werror','-O1',
                '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                here/(name+'.cpp'),'-o',test],check=True)
        sp.run([test],check=True)
    print('PASS WPSS05 IOKit requests and both DRV2 banks in read-only memory, invalid lengths and geometry')
    for name in ('GpuControlTest','EqualTest'):
        test=Path(tmp)/name
        sp.run(['clang++','-DWPSS_VERSION=6','-std=c++17','-Wall','-Wextra','-Werror','-O1',
                '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                here/(name+'.cpp'),'-o',test],check=True)
        sp.run([test],check=True)
    print('PASS WPSS06 one-shot TCS1, 2004 delay/IRQ cases, stale bits, busy, peer change and dropped writes')
    from report06 import check as validate06
    samples=b''.join(b'T733 WPSS06 '+line+b'\r\n' for line in [
        b'gpu=7 zap=6', b'pre cfg=800c8104 mask=1 irq=0 status=1 enable=0 ctrl=0',
        b'result=complete submitted=1 complete=1 late=0 polls=1 irq_seen=0 cmd=10101,10101,10101',
        b'cleaned=1 status=1 enable=0 wait=0 ctrl=0 mask=1 irq=0 gpu=1',b'done=1'])
    assert not validate06(samples)['slot1_pending_observed']
    assert validate06(samples.replace(b'irq_seen=0',b'irq_seen=2'))['slot1_pending_observed']
    for bad in [samples[:-4],samples+b'panic(cpu',samples+b'T733 WPSS06 done=0\n',
                samples.replace(b'cleaned=1',b'cleaned=0'),samples.replace(b'10101,',b'101,',1),
                samples.replace(b'polls=1',b'polls=101'),samples.replace(b'mask=1',b'mask=3')]:
        try:
            validate06(bad)
        except ValueError:
            continue
        raise AssertionError('Unsafe WPSS06 capture accepted')
    print('PASS WPSS06 report, both IRQ outcomes and seven rejected captures')
    for name in ('GpuControlTest','RailTest'):
        test=Path(tmp)/name
        sp.run(['clang++','-DWPSS_VERSION=7','-std=c++17','-Wall','-Wextra','-Werror','-O1',
                '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                here/(name+'.cpp'),'-o',test],check=True)
        sp.run([test],check=True)
    print('PASS WPSS07: 1584 IRQ/timing cases, 1203 late completions, stale/partial status, rollback and write faults')
    from report07 import check as validate07
    rows=[b'gpu=7 zap=6',b'db=0 cx=30000/6 mx=30010/8 xo=300b0/3',
          b'pre cfg=800c8104 mask=1 irq=0 status=1 enable=0 ctrl=0',
          b'safe=1 raised_request=1 restored=1 retry=0']
    for step in (b'guard',b'raise',b'restore'):
        rows.extend([b'step='+step+b' result=complete submitted=1 complete=1 late=0 polls=2 irq_seen=0 cmd=10101,10101,10101',
                     b'post='+step+b' cleaned=1 status=1 enable=0 wait=0 ctrl=0 mask=1 irq=0 gpu=1'])
    rows.append(b'done=1')
    packet=b''.join(b'T733 WPSS07 '+r+b'\r\n' for r in rows)
    assert len(validate07(packet))==3 and validate07(packet.replace(b'irq_seen=0',b'irq_seen=2'))['restore']['irq_seen']==2
    for bad in ([packet.replace(r,b'') for r in rows]+[
            packet.replace(b'restored=1',b'restored=0'),packet.replace(b'cleaned=1',b'cleaned=0',1),
            packet.replace(b'10101,',b'101,',1),packet+b'panic(cpu',packet+b'T733 WPSS07 done=0\n',
            packet.replace(b'polls=2',b'polls=101',1),packet.replace(b'retry=0',b'retry=1')]):
        try:
            validate07(bad)
        except ValueError:
            continue
        raise AssertionError('Invalid WPSS07 capture accepted')
    print('PASS WPSS07 report: complete cycle and 18 invalid captures')
    for name in ('GpuControlTest','PasCycleTest'):
        test=Path(tmp)/name
        sp.run(['clang++','-DWPSS_VERSION=8','-std=c++17','-Wall','-Wextra','-Werror','-O1',
                '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                here/(name+'.cpp'),'-o',test],check=True)
        sp.run([test],check=True)
    print('PASS WPSS08: 10 PAS paths, 1503 rail delays, busy slots, peer stability and failures')
    for name in ('GpuControlTest','PasCycleTest','ScmCallTest'):
        test=Path(tmp)/name
        sp.run(['clang++','-DWPSS_VERSION=9','-std=c++17','-Wall','-Wextra','-Werror','-O1',
                '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                here/(name+'.cpp'),'-o',test],check=True)
        sp.run([test],check=True)
    print('PASS WPSS09: 4098 resume lengths, 22 busy cases, terminal errors, 4 suspended PAS stages')
    from report08 import check as validate08
    lines=[b'link=0 verified=340 notified=1',b'gpu=7 zap=6',
           b'power=1 slot=1 prior=2,2,3 mailbox=728']
    for op in (b'1',b'2',b'5',b'6'):
        lines.extend([b'PAS begin='+op,b'PAS op='+op+b' transport=0 rc=0'])
    lines.extend([b'safe=1 on=1 raised=1 init=1 started=1 stopped=1 restored=1 off=1 gpu=1',
                  b'stage=observe valid=1 reserved=1 copied=1 retry=0 cycle=1'])
    lines.extend(rows[4:-1])
    lines.extend([b'samples=3 responded=1 queues=1 ready=1 fault=0 queued=16',b'done=1'])
    pkt=b''.join(b'T733 WPSS08 '+row+b'\n' for row in lines)
    assert validate08(pkt)['max_queued']==16
    negatives=[pkt.replace(line,b'') for line in lines]
    negatives.extend([pkt.replace(b'PAS op=5 transport=0 rc=0',b'PAS op=5 transport=0 rc=1'),
                      pkt.replace(b'fault=0',b'fault=1'),pkt.replace(b'samples=3',b'samples=1'),
                      pkt.replace(b'cleaned=1',b'cleaned=0'),pkt.replace(b'restored=1',b'restored=0'),
                      pkt.replace(b'stopped=1',b'stopped=0'),pkt+b'panic(cpu'])
    for bad in negatives:
        try:
            validate08(bad)
        except ValueError:
            continue
        raise AssertionError('Unsafe WPSS08 result accepted')
    print('PASS WPSS08 log checks and',len(negatives),'rejected captures')
    pkt9=pkt.replace(b'WPSS08',b'WPSS09')
    for op in (b'1',b'2',b'5',b'6'):
        begin=b'T733 WPSS09 PAS begin='+op+b'\n'
        pkt9=pkt9.replace(begin,begin+b'T733 WPSS09 SCM op='+op+b' resumes=17 busy_retries=1 pending=0\n')
    assert validate08(pkt9+pkt9,9)['scm'][1]['resumes']==17
    bad9=[pkt,pkt9.replace(b'pending=0',b'pending=1',1),
          pkt9.replace(b'resumes=17',b'resumes=4097',1),
          pkt9.replace(b'busy_retries=1',b'busy_retries=21',1),
          pkt9.replace(b'SCM op=1',b'SCM op=2',1),
          pkt9.replace(b'rc=0',b'rc=unknown',1),
          pkt9.replace(b'transport=0',b'transport=1',1)]
    for bad in bad9:
        try:
            validate08(bad,9)
        except ValueError:
            continue
        raise AssertionError('Unsafe WPSS09 result accepted')
    print('PASS WPSS09 replay and',len(bad9),'rejected captures')
    # Replay isolated USB captures, never the live console or connected tablet.
    replay=Path(tmp)/'replay'
    script=replay/'rebuild76/wifi/observe03.py'
    script.parent.mkdir(parents=True)
    for filename in ('observe03.py','report08.py','report07.py'):
        (script.parent/filename).write_bytes((here/filename).read_bytes())
    verified=replay/'device/build/wpss09/verified'
    verified.parent.mkdir(parents=True)
    verified.touch()
    capture=replay/'logs/t733-console/t733-test.raw'
    capture.parent.mkdir(parents=True)
    desktop=b'disk1s1 mount-complete volume Data\nexec-success pid=27 name=SpringBoard\n'
    for content,code,message in (
            (pkt9,0,b'SpringBoard started'),
            (bad9[1],1,b'power recovery not confirmed'),
            (b'T733 WPSS09 safe=0\n',1,b'power recovery not confirmed'),
            (b'T733 WPSS09 done=0 preflight\n',1,b'wireless test did not complete'),
            (b'T733 WPSS09 done=0\n',1,b'wireless test did not complete'),
            (b'T733 WPSS09 done=1',1,b'Timed out'),
            (b'T733 WPSS09 done=1\npanic(cpu',2,b'panic(cpu')):
        capture.write_bytes(desktop+content)
        run=sp.run(['python3','-B',script,'1','wpss09'],stdout=sp.PIPE,stderr=sp.STDOUT,timeout=6)
        assert run.returncode==code and message in run.stdout,run.stdout
    print('PASS WPSS09 observer: success, pending, unsafe, preflight, failure, incomplete line, panic')
    for name in ('GpuControlTest','PasCycleTest','ScmCallTest','GlinkVersionTest'):
        test=Path(tmp)/name
        sp.run(['clang++','-DWPSS_VERSION=10','-std=c++17','-Wall','-Wextra','-Werror','-O1',
                '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                here/(name+'.cpp'),'-o',test],check=True)
        sp.run([test],check=True)
    print('PASS WPSS10 PAS, rails, GLINK headers, ACK ordering, channel peek, wrap, unstable snapshots, dropped writes')
    pkt10=pkt9.replace(b'WPSS09',b'WPSS10')
    info=(b'T733 WPSS10 glink reason=ipcrtr cmd=0 version=1 features=3 selected=1 sent=1 ack=1 drained=1 failed=0\n'
          b'T733 WPSS10 channels opens=1 ipcrtr=1 cid=7 tail=16 head=16\n')
    pkt10=pkt10.replace(b'T733 WPSS10 done=1',info+b'T733 WPSS10 done=1')
    assert validate08(pkt10,10)['glink']['cid']==7
    noopen=pkt10.replace(b'reason=ipcrtr',b'reason=negotiated').replace(b'opens=1 ipcrtr=1 cid=7',b'opens=0 ipcrtr=0 cid=0')
    assert not validate08(noopen,10)['glink']['ipcrtr']
    for a,b in [(b'features=3',b'features=0'),(b'cmd=0',b'cmd=1'),(b'ack=1',b'ack=0'),
                (b'drained=1',b'drained=0'),(b'ipcrtr=1',b'ipcrtr=0'),(b'sent=1',b'sent=0'),
                (b'opens=1',b'opens=0'),(b'cid=7',b'cid=0'),(b'tail=16',b'tail=8'),(info,b'')]:
        try:
            validate08(pkt10.replace(a,b),10)
        except ValueError:
            continue
        raise AssertionError(a)
    verified=replay/'device/build/wpss10/verified'
    verified.parent.mkdir(parents=True)
    verified.touch()
    capture.write_bytes(desktop+pkt10)
    sp.run(['python3','-B',script,'3','wpss10'],stdout=sp.DEVNULL,timeout=6,check=True)
    print('PASS WPSS10 observer and GLINK report including 10 invalid captures')
    for name in ('GpuControlTest','PasCycleTest','ScmCallTest','GlinkVersionTest','IpcrtrTest'):
        test=Path(tmp)/name
        sp.run(['clang++','-DWPSS_VERSION=11','-std=c++17','-Wall','-Wextra','-Werror','-O1',
                '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                here/(name+'.cpp'),'-o',test],check=True)
        sp.run([test],check=True)
    print('PASS WPSS11 GLINK/IPCRTR including both HELLO orderings, ACK, buffer requests, wrap, concurrency, invalid control data')
    pkt11=pkt10.replace(b'WPSS10',b'WPSS11').replace(b'queued=16',b'queued=80').replace(b'opens=1',b'opens=3')
    qr=(b'T733 WPSS11 ipcrtr reason=ok open=1 offered=1 available=1 request=0 grant=0 skipped=2 last=14 packets=7 tx=120 failed=0\n'
        b'T733 WPSS11 qrtr sent=1 received=1 complete=1 drained=1 version=1 node=13\n')
    pkt11=pkt11.replace(b'T733 WPSS11 done=1',qr+b'T733 WPSS11 done=1')
    assert validate08(pkt11,11)['qrtr']['node']==13
    for a,b in [(b'open=1',b'open=0'),(b'available=1',b'available=0'),(b'offered=1',b'offered=0'),
                (b'received=1',b'received=0'),(b'qrtr sent=1',b'qrtr sent=0'),
                (b'complete=1 drained=1',b'complete=0 drained=1'),(b'node=13',b'node=1'),
                (b'tx=120',b'tx=1444'),(b'grant=0',b'grant=1'),(qr,b'')]:
        try:
            validate08(pkt11.replace(a,b),11)
        except ValueError:
            continue
        raise AssertionError(a)
    verified=replay/'device/build/wpss11/verified'
    verified.parent.mkdir(parents=True)
    verified.touch()
    capture.write_bytes(desktop+pkt11)
    sp.run(['python3','-B',script,'3','wpss11'],stdout=sp.DEVNULL,timeout=6,check=True)
    print('PASS WPSS11 observer and IPCRTR report including 10 invalid captures')
    for name in ('GpuControlTest','PasCycleTest','ScmCallTest','GlinkVersionTest','WlfwTest'):
        test=Path(tmp)/name
        sp.run(['clang++','-DWPSS_VERSION=12','-std=c++17','-Wall','-Wextra','-Werror','-O1',
                '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                here/(name+'.cpp'),'-o',test],check=True)
        sp.run([test],check=True)
    info=(b'T733 WPSS12 service adverts=2 seen=2 instance=769 port=22 rx=6 type=1 free=1\n'
          b'T733 WPSS12 qmi sent=4 replies=4 acks=4 resumed=0 indications=0 last=76 err=0 status=1 ready=1\n'
          b'T733 WPSS12 target fields=7 chip=26448 board=255 soc=7 bar=1 size=2097152\n')
    pkt12=pkt11.replace(b'WPSS11',b'WPSS12').replace(b'packets=7 tx=120',b'packets=17 tx=472')
    pkt12=pkt12.replace(b'T733 WPSS12 done=1',info+b'T733 WPSS12 done=1')
    assert validate08(pkt12,12)['wlfw']['board']==255
    for a,b in [(b'port=22',b'port=0'),(b'node=13',b'node=12'),(b'instance=769',b'instance=1'),
                (b'replies=4',b'replies=3'),(b'acks=4',b'acks=3'),(b'err=0',b'err=5'),
                (b'bar=1',b'bar=0'),(b'fields=7',b'fields=2'),(b'tx=472',b'tx=480'),
                (b'rx=6',b'rx=5'),(info,b''),(b'stopped=1',b'stopped=0')]:
        try:validate08(pkt12.replace(a,b),12)
        except ValueError:continue
        raise AssertionError(a)
    verified=replay/'device/build/wpss12/verified'
    verified.parent.mkdir(parents=True)
    verified.touch()
    capture.write_bytes(desktop+pkt12)
    sp.run(['python3','-B',script,'3','wpss12'],stdout=sp.DEVNULL,timeout=6,check=True)
    print('PASS WPSS12 QRTR, QMI, WLFW, observer, 12 invalid captures')
    test=Path(tmp)/'boardtransfer'
    sp.run(['clang++','-std=c++17','-Wall','-Wextra','-Werror','-O1',
            '-fsanitize=address,undefined','-fno-sanitize-recover=all',
            here/'BoardTransferTest.cpp','-o',test],check=True)
    sp.run([test,fw/'qca6750'],check=True)
    print('PASS offline WLFW BDF encoder, regdb and four antenna variants, response faults')
    test=Path(tmp)/'WlfwReuseTest'
    sp.run(['clang++','-DWPSS_VERSION=13','-std=c++17','-Wall','-Wextra','-Werror','-O1',
            '-fsanitize=address,undefined','-fno-sanitize-recover=all',
            here/'WlfwTest.cpp','-o',test],check=True)
    sp.run([test],check=True)
    info13=(b'T733 WPSS13 reuse count=5 last=52 max=2048\n'
            b'T733 WPSS13 resources groups=3 count=16 seen=7 invalid=0 smpb=182\n'
            b'T733 WPSS13 vrm valid=1 xo=40000 cx=40010 rf=40020\n')
    pkt13=pkt12.replace(b'WPSS12',b'WPSS13').replace(b'packets=17 tx=472',b'packets=22 tx=512')
    pkt13=pkt13.replace(b'T733 WPSS13 done=1',info13+b'T733 WPSS13 done=1')
    assert validate08(pkt13,13)['reuse']==5 and validate08(pkt13,13)['vrm_identified']
    partial=pkt13.replace(b'seen=7',b'seen=3').replace(b'valid=1 xo=40000 cx=40010 rf=40020',b'valid=0 xo=0 cx=0 rf=0')
    assert not validate08(partial,13)['vrm_identified']
    for a,b in [(b'max=2048',b'max=2049'),(b'count=5',b'count=65'),(b'tx=512',b'tx=536'),
                (b'reuse count=5',b'reuse count=4'),(b'seen=7',b'seen=3'),(b'cx=40010',b'cx=40000'),
                (b'rf=40020',b'rf=30020'),(b'last=52',b'last=0'),(info13,b'')]:
        try:validate08(pkt13.replace(a,b),13)
        except ValueError:continue
        raise AssertionError(a)
    verified=replay/'device/build/wpss13/verified'
    verified.parent.mkdir(parents=True)
    verified.touch()
    capture.write_bytes(desktop+pkt13)
    sp.run(['python3','-B',script,'3','wpss13'],stdout=sp.DEVNULL,timeout=6,check=True)
    print('PASS WPSS13 repeated intent requests, WPSS12 failure reproduction, 9 invalid logs and observer')
    test=Path(tmp)/'boardsession'
    sp.run(['clang++','-std=c++17','-Wall','-Wextra','-Werror','-O1',
            '-fsanitize=address,undefined','-fno-sanitize-recover=all',
            here/'BoardSessionTest.cpp','-o',test],check=True)
    sp.run([test,fw/'qca6750'],check=True)
    print('PASS offline board sessions, 14 segments, four variants and four completion orders, flow control and malformed responses')
    for name in ('GpuControlTest','VrmAuditTest'):
        test=Path(tmp)/name
        sp.run(['clang++','-DWPSS_VERSION=14','-std=c++17','-Wall','-Wextra','-Werror','-O1',
                '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                here/(name+'.cpp'),'-o',test],check=True)
        sp.run([test],check=True)
    print('PASS WPSS14 GPU control, CMD DB table bounds, duplicate, low bits, alias and type diagnostics')
    from report14 import check as audit
    pkt14=b''
    for i in range(3):
        def record14(s):
            return f'T733 WPSS14 {s}\n'.encode()
        pkt14+=record14(f'sample={i} cfg=800c8104 irq_en=1 irq=0,0')
        for slot in (0,1):
            key=f'sample={i} slot={slot} '
            pkt14+=record14(key+'ctrl=0 status=1 enabled=0 wait=0')
            pkt14+=record14(key+'addr017=30010,30000,300b0 votes017=2,2,3')
            pkt14+=record14(key+'cmd=0,0,0,0,0,0,0,0')
        pkt14+=record14(f'db={i} groups=4 entries=66 rows=3 seen=182 dup=0 group=0 type=0 low=182 alias=0')
        for j,r in enumerate((1,7,8)):
            pkt14+=record14(f'row={i} seq={j} smpb={r} group=4 index={j} addr=400{j}1')
    pkt14+=record14('done=3 gpu=1')
    assert audit(pkt14+pkt14)['low_bits']=='0x182'
    for a,b in [(b'row=2',b'row=1'),(b'done=3',b'done=2'),(b'low=182',b'low=0'),
                (b'addr=40001',b'addr=0'),(b'slot=1',b'slot=0'),(b'db=1',b'db=2'),
                (b'group=4 index=0',b'group=4 index=66')]:
        try:audit(pkt14.replace(a,b,1))
        except ValueError:continue
        raise AssertionError(a)
    for module in ['report05.py','report14.py']:
        (script.parent/module).write_bytes((here/module).read_bytes())
    verified=replay/'device/build/wpss14/verified'
    verified.parent.mkdir(parents=True)
    verified.touch()
    capture.write_bytes(desktop+pkt14)
    sp.run(['python3','-B',script,'3','wpss14'],stdout=sp.DEVNULL,timeout=6,check=True)
    print('PASS WPSS14 observer, repeated full snapshots and seven malformed reports')
    test=Path(tmp)/'hostranges'
    sp.run(['clang++','-std=c++17','-Wall','-Wextra','-Werror','-O1',
            '-fsanitize=address,undefined','-fno-sanitize-recover=all',
            here/'HostRangesTest.cpp','-o',test],check=True)
    dt=report()
    msa=dt['reservations']['wlan_fw_mem']
    ranges=[int(v,16) for v in dt['bus']['geometry']+[msa['base'],msa['size']]]
    assert sp.check_output([test])==struct.pack('<BH6Q',0x1f,48,*ranges,0,0)
    print('PASS host-only DDR TLV matches T733 DT geometry and MSA, CE/DP MSI assignments')
    for version in (13,15):
        test=Path(tmp)/'bindings'
        sp.run(['clang++',f'-DWPSS_VERSION={version}','-std=c++17','-Wall','-Wextra','-Werror','-O1',
                '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                here/'VrmBindingsTest.cpp','-o',test],check=True)
        sp.run([test],check=True)
    print('PASS WPSS14 reduced rail table, WPSS13 reproduction and WPSS15 identical bindings only')
    for name in ('GpuControlTest','VrmReadTest'):
        test=Path(tmp)/name
        sp.run(['clang++','-DWPSS_VERSION=15','-std=c++17','-Wall','-Wextra','-Werror','-O1',
                '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                here/(name+'.cpp'),'-o',test],check=True)
        sp.run([test],check=True)
    print('PASS WPSS15 nine fixed reads, IRQ, faults, dropped writes, late replies, ownership and stale-state checks')
    from report15 import check as verify15
    lines15=['gpu=7 zap=6','db=1 repeat=7 bad=0 addr=40000,40100,40200',
             'pre cfg=800c8104 mask=1 irq=0 status=1 enable=0 ctrl=0']
    for i in range(9):
        lines15.append(f'index={i} addr={0x40000+256*(i//3)+4*(i%3):x} state=10101 raw={(900,1,0)[i%3]:x}')
    lines15+=['result=ok sent=9 complete=9 cleaned=9 polls=18 irq=0 last=10101 idle=1','done=1']
    pkt15=''.join('T733 WPSS15 '+s+'\n' for s in lines15).encode()
    assert verify15(pkt15+pkt15)['smpb7']==(900,1,0)
    for a,b in [(b'raw=1',b'raw=2'),(b'cleaned=9',b'cleaned=8'),(b'index=5',b'index=2'),
                (b'addr=40004',b'addr=40204'),(b'bad=0',b'bad=1'),(b'idle=1',b'idle=0'),
                (b'state=10101',b'state=101'),(b'done=1',b'done=0')]:
        try:verify15(pkt15.replace(a,b,1))
        except ValueError:continue
        raise AssertionError(a)
    (script.parent/'report15.py').write_bytes((here/'report15.py').read_bytes())
    verified=replay/'device/build/wpss15/verified'
    verified.parent.mkdir(parents=True)
    verified.touch()
    capture.write_bytes(desktop+pkt15)
    sp.run(['python3','-B',script,'3','wpss15'],stdout=sp.DEVNULL,timeout=6,check=True)
    print('PASS WPSS15 observer and eight rejected captures')
    for name in ('GpuControlTest','VrmReadTest'):
        test=Path(tmp)/name
        sp.run(['clang++','-DWPSS_VERSION=16','-std=c++17','-Wall','-Wextra','-Werror','-O1',
                '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                here/(name+'.cpp'),'-o',test],check=True)
        sp.run([test],check=True)
    print('PASS WPSS16 fixed ARC and VRM targets, timing, stale replies, control mismatches and fault paths')
    from report16 import check as verify16
    def frame16(ref):
        lines=lines15[:3]
        values=ref[:3]+[0]*9+ref[3:]
        ctrl=[0x30010,0x30000,0x300b0]
        for i,a in enumerate(ctrl+[0x40000+j*256+k for j in range(3) for k in (0,4,8)]+ctrl):
            lines.append(f'index={i} addr={a:x} state=10101 raw={values[i]:x}')
        bits=sum(1<<i for i,v in enumerate(ref) if v==[2,2,3,2,2,3][i])
        lines.extend([f'reference={bits:x} expected=2,2,3',
            'result=ok sent=15 complete=15 cleaned=15 polls=30 irq=0 last=10101 idle=1','done=1'])
        return ''.join('T733 WPSS16 '+s+'\n' for s in lines).encode()
    for mask in range(64):
        pkt16=frame16([v if (1<<i)&mask else 0 for i,v in enumerate([2,2,3]*2)])
        result16=verify16(pkt16+pkt16)
        assert result16['arc_match']==(mask==63) and result16['smpb8']==(0,0,0)
    for a,b in [(b'reference=3f',b'reference=0'),(b'cleaned=15',b'cleaned=14'),
                (b'index=14',b'index=11'),(b'addr=40004',b'addr=40204'),(b'bad=0',b'bad=1'),
                (b'idle=1',b'idle=0'),(b'state=10101',b'state=101'),(b'done=1',b'done=0'),
                (b'addr=40004 state=10101 raw=0',b'addr=40004 state=10101 raw=2')]:
        try:verify16(pkt16.replace(a,b,1))
        except ValueError:continue
        raise AssertionError(a)
    (script.parent/'report16.py').write_bytes((here/'report16.py').read_bytes())
    verified=replay/'device/build/wpss16/verified'
    verified.parent.mkdir(parents=True)
    verified.touch()
    capture.write_bytes(desktop+pkt16)
    sp.run(['python3','-B',script,'3','wpss16'],stdout=sp.DEVNULL,timeout=6,check=True)
    print('PASS WPSS16 observer, 64 control masks and nine rejected reports')
    test=Path(tmp)/'boardwire'
    sp.run(['clang++','-std=c++17','-Wall','-Wextra','-Werror','-O1',
            '-fsanitize=address,undefined','-fno-sanitize-recover=all',
            here/'BoardWireTest.cpp','-o',test],check=True)
    sp.run([test,fw/'qca6750'],check=True)
    print('PASS offline board QRTR v1/v3 framing, reverse flow control, intent reuse and reordered completions')
    test=Path(tmp)/'cpr'
    sp.run(['clang++','-DWPSS_VERSION=17','-std=c++17','-Wall','-Wextra','-Werror','-O1',
            '-fsanitize=address,undefined','-fno-sanitize-recover=all',
            here/'CprTest.cpp','-o',test],check=True)
    sp.run([test],check=True)
    print('PASS host-only WLFW 0x24 CPR metadata, absent, zero, unsigned values, length and duplicate rejection')
    for name in ('GpuControlTest','PasCycleTest','ScmCallTest','GlinkVersionTest','WlfwTest','VrmBindingsTest'):
        test=Path(tmp)/name
        sp.run(['clang++','-DWPSS_VERSION=17','-std=c++17','-Wall','-Wextra','-Werror','-O1',
                '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                here/(name+'.cpp'),'-o',test],check=True)
        sp.run([test],check=True)
    print('PASS WPSS17 full short PAS cycle, resource binding, WLFW capacity tracking, CPR and chain capability')
    pkt17=pkt13.replace(b'WPSS13',b'WPSS17').replace(b'groups=3 count=16',b'groups=4 count=66')
    pkt17=pkt17.replace(b'smpb=182',b'smpb=186').replace(b'cx=40010 rf=40020',b'cx=40100 rf=40200')
    pkt17=pkt17.replace(b'free=1',b'free=30')
    pkt17+=(b'T733 WPSS17 caps cpr=1 mv=972 chain=1 streams=2\n'
            b'T733 WPSS17 buffers need=6224 available=3 smallest=8192\n'
            b'T733 WPSS17 window high=0 low=1642070016\n')
    assert validate08(pkt17,17)['capabilities']['large']==3
    for a,b in [(b'streams=2',b'streams=3'),(b'chain=1',b'chain=0'),(b'cpr=1',b'cpr=0'),(b'free=30',b'free=65'),
                (b'smallest=8192',b'smallest=2048'),(b'available=3',b'available=0'),(b'free=30',b'free=2'),
                (b'high=0',b'high=1'),(b'cx=40100',b'cx=40010'),(b'off=1',b'off=0')]:
        try:validate08(pkt17.replace(a,b,1),17)
        except ValueError:continue
        raise AssertionError(a)
    verified=replay/'device/build/wpss17/verified'
    verified.parent.mkdir(parents=True)
    verified.touch()
    capture.write_bytes(desktop+pkt17)
    sp.run(['python3','-B',script,'3','wpss17'],stdout=sp.DEVNULL,timeout=6,check=True)
    print('PASS WPSS17 observer and ten invalid reports')
    test=Path(tmp)/'event'
    sp.run(['clang++','-std=c++17','-Wall','-Wextra','-Werror','-O1',
            '-fsanitize=address,undefined','-fno-sanitize-recover=all',
            here/'FirmwareEventsTest.cpp','-o',test],check=True)
    sp.run([test],check=True)
    print('PASS offline WLFW firmware, memory, calibration, pin and init events, malformed frames and duplicate TLVs')
    for name in ('CprTableTest','RegdbTest','GpuControlTest','PasCycleTest','ScmCallTest','GlinkVersionTest','VrmBindingsTest'):
        test=Path(tmp)/name
        sp.run(['clang++','-DWPSS_VERSION=18','-std=c++17','-Wall','-Wextra','-Werror','-O1',
                '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                here/(name+'.cpp'),'-o',test],check=True)
        sp.run([test]+([fw/'qca6750/regdb.bin'] if name=='RegdbTest' else []),check=True)
    print('PASS WPSS18 TCS read consistency, 16 RegDB exchanges, 12 metadata gates and 4 protocol faults')
    pkt18=pkt17.replace(b'WPSS17',b'WPSS18').replace(b'packets=22 tx=512',b'packets=32 tx=25288')
    pkt18=pkt18.replace(b'port=22',b'port=10').replace(b'status=1 ready=1',b'status=0 ready=1')
    pkt18=pkt18.replace(b'fields=7 chip=26448',b'fields=5 chip=1').replace(b'mv=972 chain=1 streams=2',b'mv=949 chain=0 streams=0')
    pkt18+=(b'T733 WPSS18 tcs stable=1 hits=2 peak=950 offset=204 ties=1\n'
            b'T733 WPSS18 regdb sent=4 ack=5 replies=4 rxflow=1 txflow=1 bytes=24736 payload=24278 complete=1\n')
    assert validate08(pkt18,18)['regdb']['payload']==24278
    for a,b in [(b'offset=204',b'offset=208'),(b'peak=950',b'peak=0'),(b'ties=1',b'ties=2'),
                (b'ack=5',b'ack=4'),(b'rxflow=1',b'rxflow=0'),(b'bytes=24736',b'bytes=24664'),
                (b'payload=24278',b'payload=1'),(b'tx=25288',b'tx=25280'),(b'chip=1',b'chip=2')]:
        assert a in pkt18
        try:validate08(pkt18.replace(a,b,1),18)
        except ValueError:continue
        raise AssertionError(a)
    verified=replay/'device/build/wpss18/verified'
    verified.parent.mkdir(parents=True)
    verified.touch()
    capture.write_bytes(desktop+pkt18)
    sp.run(['python3','-B',script,'3','wpss18'],stdout=sp.DEVNULL,timeout=6,check=True)
    print('PASS WPSS18 observer, control and data byte accounting and nine rejected reports')
    test=Path(tmp)/'reg19'
    sp.run(['clang++','-DWPSS_VERSION=19','-std=c++17','-Wall','-Wextra','-Werror','-O1',
            '-fsanitize=address,undefined','-fno-sanitize-recover=all',
            here/'RegdbTest.cpp','-o',test],check=True)
    sp.run([test,fw/'qca6750/regdb.bin'],check=True)
    pkt19=pkt18.replace(b'WPSS18',b'WPSS19').replace(b'packets=32 tx=25288',b'packets=31 tx=25280').replace(b'rxflow=1',b'rxflow=0')
    pkt19+=b'T733 WPSS19 reject type=0 length=0 tag=0 msg=0 result=0 code=0\n'
    assert validate08(pkt19,19)['regdb']['payload']==24278
    for a,b in [(b'rxflow=0',b'rxflow=1'),(b'code=0',b'code=1'),(b'tx=25280',b'tx=25288')]:
        try:validate08(pkt19.replace(a,b),19)
        except ValueError:continue
        raise AssertionError(a)
    verified=replay/'device/build/wpss19/verified'
    verified.parent.mkdir(parents=True)
    verified.touch()
    capture.write_bytes(desktop+pkt19)
    sp.run(['python3','-B',script,'3','wpss19'],stdout=sp.DEVNULL,timeout=6,check=True)
    print('PASS WPSS19 GLINK pacing, independent acknowledgements, reverse QRTR control and diagnostic checks')
    test=Path(tmp)/'board20'
    sp.run(['clang++','-DWPSS_VERSION=20','-std=c++17','-Wall','-Wextra','-Werror','-O1',
            '-fsanitize=address,undefined','-fno-sanitize-recover=all',
            here/'RegdbTest.cpp','-o',test],check=True)
    sp.run([test,fw/'qca6750/regdb.bin',fw/'qca6750/bdwlan.elf'],check=True)
    pkt20=pkt19.replace(b'WPSS19',b'WPSS20').replace(b'packets=31 tx=25280',b'packets=52 tx=86232')
    pkt20=pkt20.replace(b'sent=4 ack=5 replies=4',b'sent=14 ack=15 replies=14').replace(b'bytes=24736',b'bytes=85600')
    pkt20+=b'T733 WPSS20 after_bdf idle=40 end=1\n'
    pkt20+=b'T733 WPSS20 bdf bytes=59900 ready=1 init=0 cal=0 msa=0 pins=0\n'
    assert validate08(pkt20,20)['bdf']['events']['ready']==1
    none=pkt20.replace(b'59900 ready=1',b'59900 ready=0').replace(b'packets=52 tx=86232',b'packets=51 tx=86224')
    assert validate08(none,20)['bdf']['events']['ready']==0
    assert validate08(pkt20.replace(b'ready=1 init=0',b'ready=0 init=1').replace(b'idle=40',b'idle=3'),20)['bdf']['events']['init']==1
    for a,b in [(b'idle=40 end=1',b'idle=3 end=1'),(b'59900',b'59899'),(b'cal=0 msa',b'cal=33 msa'),(b'ack=15',b'ack=14'),
                (b'replies=14',b'replies=13'),(b'bytes=85600',b'bytes=85528'),(b'tx=86232',b'tx=86224'),
                (b'code=0',b'code=1'),(b'off=1',b'off=0'),(b'packets=52',b'packets=20')]:
        assert a in pkt20
        try:validate08(pkt20.replace(a,b,1),20)
        except ValueError:continue
        raise AssertionError(a)
    verified=replay/'device/build/wpss20/verified'
    verified.parent.mkdir(parents=True)
    verified.touch()
    capture.write_bytes(desktop+pkt20)
    sp.run(['python3','-B',script,'3','wpss20'],stdout=sp.DEVNULL,timeout=6,check=True)
    print('PASS WPSS20 14 segments, 16 pacing and event combinations, 10 malformed reports and observer')
