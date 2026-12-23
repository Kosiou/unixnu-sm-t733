"""Read a synthetic ext4 image with the same fixed file request, never use ADB."""
from radio_identity import parse,save,library,lookup
from pathlib import Path
import subprocess as sp, tempfile, os
def reject(fn,*a):
    try:fn(*a)
    except ValueError:return
    raise AssertionError('unexpected acceptance')
addr=b':'.join([b'02', b'00', b'00', b'00', b'00', b'01'])
with tempfile.TemporaryDirectory() as d:
    folder=Path(d)
    private=folder/'private'
    source=folder/'root/wifi'
    source.mkdir(parents=True)
    (source/'.mac.info').write_bytes(addr+b'\n')
    image=folder/'sample'
    sp.run(['mke2fs','-t','ext4','-d',source.parent,'-q','-F',image,'8M'],check=True,capture_output=True)
    before=image.read_bytes()
    fn=library(d)
    reads=[]
    def block(i):
        reads.append(i)
        return before[i*4096:(i+1)*4096]
    assert lookup(fn,len(before),block)==parse(addr) and 1<len(reads)<=32
    assert before==image.read_bytes()
    reject(lookup,fn,len(before),lambda i:bytes(4096))
    reject(lookup,fn,len(before),lambda i:bytes(4000))
    reject(lookup,fn,len(before)//2,block)
    for variant in ('link','long','missing','valid'):
        target=source/'.mac.info'
        if os.path.lexists(target):target.unlink()
        if variant=='link':target.symlink_to('/anything')
        if variant=='long':target.write_bytes(addr*2)
        if variant=='valid':target.write_bytes(addr)
        sp.run(['mke2fs','-t','ext4','-b','4096','-d',source.parent,'-q','-F',image,'8M'],check=True,capture_output=True)
        before=image.read_bytes()
        if variant=='valid':assert lookup(fn,len(before),block)==parse(addr)
        else:reject(lookup,fn,len(before),block)
    for suffix in [b'',b'\n',b'\r\n',b'\0']:save(private,parse(addr+suffix))
    for bad in [b'',b':'.join([b'00', b'00', b'00', b'00', b'00', b'00']),b':'.join([b'ff', b'ff', b'ff', b'ff', b'ff', b'ff']),b'01'+addr[2:],
                addr+b'X',addr+b'\nsecond',addr[:-1],addr.replace(b':',b'-')]:reject(parse,bad)
    reject(save,private,parse(addr[:-1]+b'2'))
    path=private/'station.bin'
    assert path.stat().st_mode&0o777==0o600
    path.chmod(0o644)
    reject(save,private,parse(addr))
    path.unlink()
    path.symlink_to(image)
    reject(save,private,parse(addr))
print('PASS synthetic ext4 fixed path, read-only image, private storage and malformed identity rejection')
