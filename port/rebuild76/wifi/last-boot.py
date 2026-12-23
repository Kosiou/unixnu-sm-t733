"""Read only the reserved SHLOG001 area of the paired T733 from TWRP."""
from pathlib import Path
import json,os,re,runpy,subprocess as sp,sys,tempfile
from radio_versions import TAGS
from boot_window import validate_header,audit_slots
if not __debug__:raise SystemExit('assertions required')
if sys.argv[1:] and (len(sys.argv)!=2 or sys.argv[1] not in TAGS[1:]):
    raise SystemExit('Expected a supported wpssNN release')
expected=sys.argv[1] if len(sys.argv)>1 else 'wpss21'
os.umask(0o077)
root=Path(__file__).resolve().parents[2]
os.chdir(root)
t=runpy.run_path('twrp-usb.py')
serial,port=t['target']()
assert port.name==t['pairing']['usb_port']()
def shell(*cmd):
    return t['adb']('-s',serial,'shell',*cmd)
def number(name):
    return int(shell('cat','/sys/class/block/sda34/'+name))
assert shell('readlink','-f','/dev/block/by-name/userdata')=='/dev/block/sda34'
assert number('size')==229267416 and number('start')==19531776
assert int(shell('cat','/sys/class/block/sda/queue/logical_block_size'))==4096
skip=number('size')//8-8192
assert skip+number('start')//8==31091707
def read(index,count):
    assert index>=0 and count>0 and index+count<=8192
    raw=sp.check_output(['adb','-s',serial,'exec-out','dd','if=/dev/block/sda34','bs=4096',
                         'skip='+str(skip+index),'count='+str(count),'status=none'],timeout=45)
    assert len(raw)==4096*count
    return raw
header=read(0,1)
boot_id,tag=validate_header(header)
dest=root/'logs'/('last-boot-%016x'%boot_id)
if dest.exists():raise SystemExit("This boot ID was collected previously, no new evidence.")
window=read(0,8192)
assert window[:4096]==header==read(0,1)
assert t['target']()==(serial,port)
with tempfile.TemporaryDirectory(dir=root/'logs') as temp:
    tmp=Path(temp)/'window'
    tmp.write_bytes(window)
    sp.run([sys.executable,'-B','device/scripts/decode-boot-log.py',tmp,Path(temp)/'report'],check=True,stdout=sp.DEVNULL)
    (Path(temp)/'report').rename(dest)
meta=json.loads((dest/'header.json').read_text())
assert meta['boot_id']==boot_id and meta['first_lba']==31091707
print('Private capture',dest.name)
print({k:meta[k] for k in ('tag','uptime_s','state','slots_written','write_errors','gpt_open','gpt_last')})
if tag!='76b-'+expected:
    raise SystemExit('Header does not identify '+expected.upper()+'. No crash can be attributed to this attempt.')
print(expected.upper(),'slot check',audit_slots(window,boot_id,tag))
