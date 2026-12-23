import struct
from boot_window import audit_slots
buf=bytearray(32*1024*1024)
tag='76b-wpss21'
def header(n):
    struct.pack_into('<8sIIQQ8I6I32s',buf,0,b'SHLOG001',1,120,4321,31091707,8192,1,32,0,33,16,509,n,n*2,n,0,0,0,2,tag.encode())
def put(i,text=b'',when=None,label=tag):
    p=4096*(33+i%509*16)
    data=('#slot %d t=%ds tag=%s\n[console]\n'%(i,(i+1)*2 if when is None else when,label)).encode()+text+b'\0'
    buf[p:p+len(data)]=data
def check():return audit_slots(buf,4321,tag)
def deny():
    try:check()
    except ValueError:return
    raise AssertionError('accepted inconsistent slots')
header(2)
put(0,b'T733 WPSS21 cod')
put(1,b'ec=1\n')
assert check()['codec'] and not check()['completed']
struct.pack_into('<8sQ',buf,len(buf)-4096,b'T733PAN1',4320)
assert not check()['same_boot_panic']
struct.pack_into('<8sQ',buf,len(buf)-4096,b'T733PAN1',4321)
assert check()['same_boot_panic']
put(1,label='76b-wpss20');deny()
put(1,when=1);deny()
put(1,when=5);deny()
put(1,when=3);deny()
put(1)
for off in (16,64,68,72,76,80,84):
    old=buf[off];buf[off]^=1;deny();buf[off]=old
header(512)
for i in range(512):put(i)
assert check()['complete_slots']==509
put(2);deny()
print('PASS slot ring, tag and boot identity, split messages, prior/current panic and inconsistent metadata')

tag='76b-wpss23'
header(2)
put(0,b'NativeUsbDebug: SID=example\nT733 WPSS',label=tag)
put(1,b'23 bank-check=6\n',label=tag)
assert check()['reported'] and check()['usb_seen'] and not check()['desktop_started']
put(0,label='76b-wpss22');deny()
print('PASS WPSS23 split observer marker and wrong tag rejection')

tag='76b-wpss24'
header(2)
put(0,b'NativeUsbDebug: SID=example\nT733 WPSS',label=tag)
put(1,b'24 survey=0 samples=3 classes=0 va64=0 cable=0\n',label=tag)
assert check()['reported'] and check()['usb_seen'] and 'codec' not in check()
put(0,label='76b-wpss23');deny()
print('PASS WPSS24 split observer marker and wrong tag rejection')

from radio_versions import TAG,PREVIOUS
for release in (PREVIOUS,TAG):
    tag='76b-'+release
    header(2)
    put(0,b'disk1s1 mount-complete volume Data\nT733 WLA',label=tag)
    put(1,b'N driver=1\nexec-success pid=10 name=SpringBoard\n',label=tag)
    assert check()['reported'] and check()['data_mounted'] and check()['desktop_started']
    put(0,b'T733 WIFI link joined=0\n',label=tag)
    assert not check()['reported']
    put(1,label='76b-wpss21');deny()
print('PASS current and prior driver markers distinguished from network statistics')
tag='76b-'+PREVIOUS
header(2)
put(0,b'vfs_unmountall(nonsystem) start\ndisk1s1 unmounting volume Data, requested by: kernel_task (pid 0)\n'
      b'disk1 nx_num_vols_mounted is 0\ndisk3s1 unmounting volume SystemCryp',label=tag)
put(1,b'tex\nNativeProcess: exception pid=1 name=launchd type=1\n'
      b'disk3 nx_num_vols_mounted is 0\nvfs_unmountall(nonsystem) end\n',label=tag)
reason=b'caller=0:  initproc exited -- exit reason namespace 2 subcode 0xa description: none\n'
def panic(ident,text):
    struct.pack_into('<8sQ4080s',buf,len(buf)-4096,b'T733PAN1',ident,text)
    return check()
r=panic(4321,reason)
assert r['panic_init_sigbus'] and r['shutdown']['data_unmounted'] and r['shutdown']['systemos']=='early'
assert r['shutdown']['init_fault_during_systemos_unmount']
assert 'panic_init_sigbus' not in panic(4320,reason)
for malformed in [reason.replace(b'0xa ',b'0xab '),reason.replace(b'namespace 2',b'namespace 1'),
                  b'truncated\0'+reason,reason.split(b' description')[0]]:
    assert not panic(4321,malformed)['panic_init_sigbus']
print('PASS retained shutdown slot order, same-boot PID 1 signal and truncated or stale panic rejection')
