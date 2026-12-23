"""Compare two ARC reads to known GPU requests. Never infer a writable VRM baseline."""
from pathlib import Path
import re,sys

def check(data):
    if b'panic(cpu' in data:raise ValueError('Kernel panic')
    lines=set(re.findall(rb'T733 WPSS16 ([^\r\n\0]+)(?=[\r\n\0])',data))
    def one(prefix):
        line,=[s for s in lines if s.startswith(prefix)]
        return line
    for line in (b'gpu=7 zap=6', b'done=1', b'db=1 repeat=7 bad=0 addr=40000,40100,40200',
                 b'pre cfg=800c8104 mask=1 irq=0 status=1 enable=0 ctrl=0'):
        if one(line.split(b'=')[0])!=line:raise ValueError('Invalid baseline or incomplete test')
    m=re.fullmatch(rb'result=ok sent=15 complete=15 cleaned=15 polls=(\d+) irq=[02] last=10101 idle=1',one(b'result='))
    if not m or not 15<=int(m[1])<=1500:raise ValueError('Invalid cleanup')
    controls=[0x30010,0x30000,0x300b0]
    addresses=controls+[0x40000+i*256+j*4 for i in range(3) for j in range(3)]+controls
    values={}
    for line in lines:
        if not line.startswith(b'index='):continue
        m=re.fullmatch(rb'index=([0-9]|1[0-4]) addr=([0-9a-f]{5}) state=10101 raw=([0-9a-f]{1,8})',line)
        if not m:raise ValueError('Invalid row')
        i,a,x=int(m[1]),int(m[2],16),int(m[3],16)
        if i in values or a!=addresses[i] or (3<=i<12 and x>(8191,1,7)[i%3]):
            raise ValueError('Conflicting row or out of range')
        values[i]=x
    if len(values)!=15:raise ValueError('Missing row')
    groups=[tuple(values[i+j] for j in range(3)) for i in range(0,15,3)]
    mask=sum(1<<i for i,v in enumerate(groups[0]+groups[4]) if v==(2,2,3)[i%3])
    if one(b'reference=')!=f'reference={mask:x} expected=2,2,3'.encode():
        raise ValueError('Incorrect reference mask')
    result=dict(zip(('before','smpb1','smpb7','smpb8','after'),groups))
    result['arc_match']=mask==63
    return result

if __name__=='__main__':print(check(Path(sys.argv[1]).read_bytes()))
