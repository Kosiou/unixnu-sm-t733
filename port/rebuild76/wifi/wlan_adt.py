"""Private, opt-in wpss radio payload only. No boot image writes or hardware access."""
from pathlib import Path
import os,stat,struct,sys
from radio_identity import DEST,ROOT
sys.path.insert(0,str(ROOT/'core/scripts'))
from unixnu.devicetree import node
BUS='/device-tree/arm-io'
WLAN=BUS+'/wlan'
COMPAT=b'qcom,wcn6750\0'

def parse(raw):
    """Keep raw node boundaries. Rebuilding /chosen can change DarwinBoot inputs."""
    if not 8<=len(raw)<=16*1024**2:raise ValueError('Unexpected ADT size')
    nodes={}
    def visit(at,parent,depth):
        if depth>16 or at+8>len(raw):raise ValueError('Bad ADT structure')
        start=at
        n,c=struct.unpack_from('<II',raw,at)
        if not 1<=n<=1024 or c>1024:raise ValueError('Bad node counts')
        props={}
        at+=8
        for _ in range(n):
            if at+36>len(raw):raise ValueError('Short ADT property')
            key,size=struct.unpack_from('<32sI',raw,at)
            key=key.rstrip(b'\0')
            if not key or len(key)>31 or b'\0' in key or key in props:raise ValueError('Bad ADT key')
            at+=36
            end=at+size
            if end>len(raw):raise ValueError('Short ADT value')
            props[key]=raw[at:end]
            at=(end+3)&~3
        name=props.get(b'name',b'')
        if len(name)<2 or name[-1:]!=b'\0' or b'\0' in name[:-1] or b'/' in name:raise ValueError('Invalid name')
        path=parent+'/'+name[:-1].decode('ascii')
        if path in nodes:raise ValueError('Duplicate ADT node')
        nodes[path]=props,start,c
        for _ in range(c):at=visit(at,path,depth+1)
        nodes[path]=props,start,c,at
        return at
    if visit(0,'',0)!=len(raw):raise ValueError('Trailing data')
    if BUS not in nodes or nodes['/device-tree'][0].get(b'compatible')!=b'J120AP\0samsung,gts7fewifi\0qcom,sm7325\0qcom,yupik\0':
        raise ValueError('Wrong board')
    return nodes

def _extend(raw,mac):
    entries=parse(raw)
    if len(mac)!=6 or mac[0]&1 or not any(mac):raise ValueError('Invalid station address')
    if any(key.split('/')[-1].split('@')[0] in ('wlan','marconi-wifi') for key in entries):
        raise ValueError('Existing WLAN device')
    props,start,count,end=entries[BUS]
    if props.get(b'device_type')!=b'arm-io\0' or {k for k in entries if k.startswith(BUS+'/')}!={
            BUS+'/'+v for v in ('intc','ufshc','mdss','adreno')}:
        raise ValueError('Unexpected wpss platform')
    extra=node('wlan',[('compatible',COMPAT),('local-mac-address',mac)])
    changed=raw[:start+4]+struct.pack('<I',count+1)+raw[start+8:end]+extra+raw[end:]
    result=parse(changed)
    if result.keys()-entries.keys()!={WLAN} or any(result[k][0]!=v[0] for k,v in entries.items()):
        raise ValueError('Unexpected ADT change')
    if result[WLAN][0]!={b'name':b'wlan\0',b'compatible':COMPAT,b'local-mac-address':mac}:
        raise ValueError('Unexpected WLAN properties')
    return changed

def paired_tree(raw):
    """Generate in memory, exclusively from the paired recovery identity."""
    parent=DEST.lstat()
    if not stat.S_ISDIR(parent.st_mode) or parent.st_mode&0o077 or parent.st_uid!=os.getuid():
        raise ValueError('Unsafe identity directory')
    with os.fdopen(os.open(DEST/'station.bin',os.O_RDONLY|os.O_NOFOLLOW|os.O_NONBLOCK),'rb') as f:
        info=os.fstat(f.fileno())
        if not stat.S_ISREG(info.st_mode) or info.st_uid!=os.getuid() or info.st_nlink!=1 or info.st_mode&0o077:
            raise ValueError('Unsafe identity file')
        return _extend(raw,f.read(7))
