"""Read only the paired T733's Samsung Wi-Fi identity. No EFS mount or partition copy."""
import ctypes as ct, resource, fcntl, os, re, runpy, stat, subprocess as sp, sys, tempfile
from contextlib import ExitStack
from pathlib import Path
if not __debug__:raise SystemExit('requires assertions')
HERE=Path(__file__).resolve().parent
ROOT=HERE.parents[1]
DEST=ROOT/'device/build/t733-radio-private'
# Run only in verified recovery. No filesystem tools are required in the ramdisk.
# No fallback to printing a whole partition, mounting, or synthesizing an address.
READ=r"""
set -eu
test "$(cat /proc/sys/kernel/random/boot_id)" = "@ID@"
test "$(id -u)" = 0
part=$(readlink -f /dev/block/by-name/efs)
test -b "$part"
case "$part" in /dev/block/sda[0-9]*) ;; *) exit 2;; esac
name=${part##*/}
grep -qx 'PARTNAME=efs' "/sys/class/block/$name/uevent"
dev=$(cat "/sys/class/block/$name/dev")
awk -v dev="$dev" '$3==dev {exit 1}' /proc/self/mountinfo
test "$(cat /sys/class/block/sda/queue/logical_block_size)" = 4096

"""
def parse(data):
    if not re.fullmatch(rb'(?:[a-fA-F0-9]{2}:){5}[a-fA-F0-9]{2}(?:\x00|\r?\n)?',data):
        raise ValueError('Wi-Fi identity unavailable or malformed')
    raw=bytes.fromhex(data[:17].replace(b':',b'').decode('ascii'))
    if raw[0]&1 or not any(raw):
        raise ValueError('invalid station address')
    return raw

def save(folder,address):
    folder.mkdir(mode=0o700,exist_ok=True)
    st=folder.lstat()
    if not stat.S_ISDIR(st.st_mode) or st.st_uid!=os.getuid() or st.st_mode&0o077:
        raise ValueError('unsafe identity directory')
    path=folder/'station.bin'
    if os.path.lexists(path):
        st=path.lstat()
        if not stat.S_ISREG(st.st_mode) or st.st_uid!=os.getuid() or st.st_nlink!=1 or st.st_mode&0o077:
            raise ValueError('unsafe identity file')
        if st.st_size!=6 or path.read_bytes()!=address:
            raise ValueError('existing identity mismatch')
        return
    with tempfile.NamedTemporaryFile(dir=folder) as temp:
        temp.write(address)
        temp.flush()
        os.fsync(temp.fileno())
        os.link(temp.name,path)

def library(folder):
    path=Path(folder)/'station.so'
    sp.run(['cc','-std=gnu11','-O2','-Werror','-Wall','-Wextra','-fPIC','-shared',
            HERE/'StationFile.c','-lext2fs','-o',path],check=True)
    fn=ct.CDLL(str(path)).station_file
    fn.restype=ct.c_int
    fn.argtypes=[ct.CFUNCTYPE(ct.c_int,ct.c_uint64,ct.c_uint,ct.c_void_p),ct.c_uint64,ct.c_void_p]
    return fn

def lookup(fn,limit,block):
    if limit%4096 or not 1<<20<=limit<=512<<20:raise ValueError('invalid partition size')
    cache={}
    failed=False
    def fetch(pos,n,dst):
        nonlocal failed
        try:
            if failed or n<=0 or n>16384 or pos+n>limit:raise ValueError()
            pages=[]
            for i in range(pos//4096,(pos+n+4095)//4096):
                if i not in cache:
                    if len(cache)>=32:raise ValueError()
                    data=block(i)
                    if len(data)!=4096:raise ValueError()
                    cache[i]=data
                pages.append(cache[i])
            start=pos%4096
            ct.memmove(dst,b''.join(pages)[start:start+n],n)
            return 1
        except Exception:
            failed=True
            return 0
    out=ct.create_string_buffer(20)
    n=fn(fn.argtypes[0](fetch),limit,out)
    cache.clear()
    if failed or n<17 or n>19:raise ValueError('no verified station file')
    return parse(out.raw[:n])

def acquire():
    t=runpy.run_path(str(ROOT/'twrp-usb.py'))
    with ExitStack() as stack:
        for p in [ROOT/'twrp-usb.py',*sorted(t['ART'].glob('wpss[0-9]*/lock')),*sorted(t['ART'].glob('usbreturn[0-9]*/lock'))]:
            lock=stack.enter_context(p.open('rb'))
            fcntl.flock(lock,fcntl.LOCK_EX|fcntl.LOCK_NB)
        serial,port=t['target']()
        if port.name!=t['pairing']['usb_port']() or t['run'](False)!=0:
            raise RuntimeError('recovery preflight failed')
        def boot():
            if t['target']()!=(serial,port):raise RuntimeError('target changed')
            return t['adb']('-s',serial,'shell',t['BOOT_ID'])
        identity=boot()
        if not re.fullmatch('[a-f0-9]{8}(?:-[a-f0-9]{4}){3}-[a-f0-9]{12}',identity):
            raise RuntimeError('bad boot ID')
        guard=READ.replace('@ID@',identity)
        def query(cmd):
            p=sp.run(['adb','-s',serial,'exec-out',guard+cmd],capture_output=True,timeout=8)
            if p.returncode or p.stderr:raise RuntimeError('read failed')
            return p.stdout
        def read(fn):
            sectors=query('cat "/sys/class/block/$name/size"')
            if not re.fullmatch(rb'[0-9]{1,8}\n',sectors):raise ValueError('unverified partition')
            def block(i):
                return query(f'dd if="$part" bs=4096 skip={i} count=1 status=none')
            return lookup(fn,int(sectors)*512,block)
        with tempfile.TemporaryDirectory(dir=ROOT/'device/build') as d:
            fn=library(d)
            address=read(fn)
            if boot()!=identity or address!=read(fn) or boot()!=identity:
                raise RuntimeError('unstable recovery or station data')
        save(DEST,address)
        print('PASS paired recovery, consistent private station identity')
if __name__=='__main__':
    os.umask(0o077)
    resource.setrlimit(resource.RLIMIT_CORE,(0,0))
    if sys.argv[1:]!=['--read-paired']:raise SystemExit('use --read-paired in recovery')
    try:acquire()
    except (ValueError,RuntimeError,sp.TimeoutExpired,OSError):
        raise SystemExit('STOP no verified Wi-Fi identity, no mount or fallback')
