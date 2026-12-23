"""Cross-check WPSS06 completion against individual command and cleanup records."""
from pathlib import Path
import re, sys

def check(data):
    if any(token in data for token in (b'panic(cpu',b'persistent store refused',b'Data refused')):
        raise ValueError('Boot failure in capture')
    lines=re.findall(rb'T733 WPSS06 ([A-Za-z0-9 =,/_-]+)(?=[\r\n\0])',data)
    def record(prefix):
        hits={line for line in lines if line.startswith(prefix)}
        if len(hits)!=1:
            raise ValueError(f'Missing or conflicting {prefix!r} record')
        return hits.pop()
    if (record(b'gpu=')!=b'gpu=7 zap=6' or
        record(b'pre ')!=b'pre cfg=800c8104 mask=1 irq=0 status=1 enable=0 ctrl=0' or
        record(b'cleaned=')!=b'cleaned=1 status=1 enable=0 wait=0 ctrl=0 mask=1 irq=0 gpu=1' or
        record(b'done=')!=b'done=1'):
        raise ValueError('Unconfirmed preflight, completion or cleanup')
    result=re.fullmatch(rb'result=complete submitted=1 complete=1 late=0 polls=(\d+) irq_seen=([0-9a-fA-F]+) cmd=([0-9a-fA-F,]+)',record(b'result='))
    if not result:
        raise ValueError('Unconfirmed command completion')
    polls=int(result[1])
    irq=int(result[2],16)
    cmds=[int(v,16) for v in result[3].split(b',')]
    if (not 1<=polls<=100 or irq not in (0,2) or len(cmds)!=3 or
        any((v&0x10100)!=0x10100 for v in cmds)):
        raise ValueError('Unexpected poll count, IRQ or command status')
    return dict(polls=polls,slot1_pending_observed=bool(irq&2),commands=[hex(v) for v in cmds])

if __name__=='__main__':
    print(check(Path(sys.argv[1]).read_bytes()))
