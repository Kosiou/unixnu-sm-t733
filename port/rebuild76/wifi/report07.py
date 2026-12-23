"""Check three separate TCS1 transactions, never infer voltage from command status."""
from pathlib import Path
import re
import sys

def check(data):
    if any(tok in data for tok in (b'panic(cpu', b'persistent store refused', b'Data refused')):
        raise ValueError('Boot failure')
    records = re.findall(rb'T733 WPSS07 ([A-Za-z0-9 =,/_-]+)(?=[\r\n\0])', data)
    def one(prefix):
        hits = {line for line in records if line.startswith(prefix)}
        if len(hits)!=1:
            raise ValueError(f'Missing or conflicting WPSS07 record {prefix!r}')
        return hits.pop()
    for line in (b'gpu=7 zap=6', b'db=0 cx=30000/6 mx=30010/8 xo=300b0/3',
                 b'pre cfg=800c8104 mask=1 irq=0 status=1 enable=0 ctrl=0',
                 b'safe=1 raised_request=1 restored=1 retry=0', b'done=1'):
        if one(line.split(b'=')[0]+b'=')!=line:
            raise ValueError(f'Expected {line!r}')
    return verify_steps(one)

def verify_steps(one):
    observed = {}
    for name in (b'guard', b'raise', b'restore'):
        result = one(b'step='+name+b' ')
        m = re.fullmatch(rb'step='+name+rb' result=complete submitted=1 complete=1 late=0 polls=(\d+) irq_seen=([02]) cmd=([0-9a-fA-F,]+)',result)
        if not m or not 1<=int(m[1])<=100:
            raise ValueError(f'Unconfirmed {name!r}')
        cmds = [int(v,16) for v in m[3].split(b',')]
        if len(cmds)!=3 or any((v&0x10100)!=0x10100 for v in cmds):
            raise ValueError(f'Incomplete command in {name!r}')
        post = one(b'post='+name+b' ')
        if post!=b'post='+name+b' cleaned=1 status=1 enable=0 wait=0 ctrl=0 mask=1 irq=0 gpu=1':
            raise ValueError(f'Invalid cleanup for {name!r}')
        observed[name.decode()] = dict(polls=int(m[1]),irq_seen=int(m[2]),cmd=[hex(v) for v in cmds])
    return observed

if __name__=='__main__':
    print(check(Path(sys.argv[1]).read_bytes()))
