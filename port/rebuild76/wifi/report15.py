"""Check WPSS15 read completions. Raw replies never authorize a later write."""
import re,sys
from pathlib import Path

def check(data):
    if b'panic(cpu' in data:raise ValueError('Kernel panic')
    lines=set(re.findall(rb'T733 WPSS15 ([^\r\n\0]+)(?=[\r\n\0])',data))
    def one(prefix):
        line,=[s for s in lines if s.startswith(prefix)]
        return line
    if (one(b'gpu=')!=b'gpu=7 zap=6' or one(b'done=')!=b'done=1' or
        one(b'db=')!=b'db=1 repeat=7 bad=0 addr=40000,40100,40200' or
        one(b'pre ')!=b'pre cfg=800c8104 mask=1 irq=0 status=1 enable=0 ctrl=0'):
        raise ValueError('Missing snapshot or invalid baseline')
    m=re.fullmatch(rb'result=ok sent=9 complete=9 cleaned=9 polls=(\d+) irq=[02] last=10101 idle=1',one(b'result='))
    if not m or not 9<=int(m[1])<=900:raise ValueError('Incomplete read or cleanup')
    rows=[s for s in lines if s.startswith(b'index=')]
    if len(rows)!=9:raise ValueError('Missing or conflicting response')
    values={}
    for row in rows:
        m=re.fullmatch(rb'index=([0-8]) addr=([0-9a-f]{5}) state=10101 raw=([0-9a-f]{1,8})',row)
        if not m:raise ValueError('Invalid command status')
        i,a,x=int(m[1]),int(m[2],16),int(m[3],16)
        if i in values or a!=0x40000+256*(i//3)+4*(i%3) or x>(8191,1,7)[i%3]:
            raise ValueError('Invalid record')
        values[i]=x
    return {k:tuple(values[3*i+j] for j in range(3)) for i,k in enumerate(('smpb1','smpb7','smpb8'))}

if __name__=='__main__':
    print(check(Path(sys.argv[1]).read_bytes()))
