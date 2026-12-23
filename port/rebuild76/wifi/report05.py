"""Summarize only complete WPSS05 snapshots. Never send commands to a device."""
import re
import sys
from pathlib import Path

def parse(data):
    if b'panic(cpu' in data or b'T733 WPSS05 done=3 gpu=1' not in data:
        raise ValueError('WPSS05 did not report three completed snapshots with a ready GPU')
    records = {}
    for line in re.findall(rb'T733 WPSS05 sample=([a-zA-Z0-9_=, ]+)',data):
        fields = dict(kv.split('=',1) for kv in ('sample='+line.decode('ascii')).split())
        n, slot = int(fields.pop('sample')), int(fields.pop('slot',-1))
        if n not in range(3) or slot not in (-1,0,1):
            raise ValueError('Unexpected snapshot index')
        for name,value in fields.items():
            parts=tuple(int(item,16) for item in value.split(','))
            if records.setdefault((n,slot,name),parts)!=parts:
                raise ValueError('Conflicting snapshots')
    def read(n,slot,key,size=1):
        parts=records.get((n,slot,key),())
        if len(parts)!=size:
            raise ValueError(f'Missing or partial snapshot {n} slot {slot} field {key}')
        return parts if size>1 else parts[0]
    rows=[]
    for n in range(3):
        cfg=read(n,-1,'cfg')
        if ((cfg>>12)&63)<2 or cfg>>27<8:
            raise ValueError('Unexpected TCS geometry')
        enable=read(n,-1,'irq_en')
        before,after=read(n,-1,'irq',2)
        for slot in (0,1):
            bit=1<<slot
            addr=read(n,slot,'addr017',3)
            votes=read(n,slot,'votes017',3)
            cmds=read(n,slot,'cmd',8)
            row=dict(irq_enabled=bool(enable&bit),pending_before=bool(before&bit),pending_after=bool(after&bit),
                     control=hex(read(n,slot,'ctrl')),status=hex(read(n,slot,'status')),
                     enabled=hex(read(n,slot,'enabled')),wait=hex(read(n,slot,'wait')),
                     gpu_pattern=addr==(0x30010,0x30000,0x300b0),votes017=votes,
                     cmd_status=tuple(hex(c) for c in cmds))
            rows.append(row)
    return rows

if __name__=='__main__':
    rows=parse(Path(sys.argv[1]).read_bytes())
    for slot in (0,1):
        seq=rows[slot::2]
        stable=seq[0]==seq[1]==seq[2]
        print('slot',slot,'all_equal',stable)
        for row in seq[:1] if stable else seq:
            print(row)
