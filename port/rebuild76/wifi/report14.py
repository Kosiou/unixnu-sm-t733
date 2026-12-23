"""Validate three read-only CMD DB samples. Never treat raw addresses as commands."""
from pathlib import Path
import re,sys
from report05 import parse as rsc

def check(data):
    tag=b'T733 WPSS14 '
    if b'panic(cpu' in data or tag+b'PAS ' in data or tag+b'power=' in data:
        raise ValueError('Unexpected kernel or power event')
    lines=set(re.findall(re.escape(tag)+rb'([^\r\n\0]+)(?=[\r\n\0])',data))
    if {s for s in lines if s.startswith(b'done=')}!={b'done=3 gpu=1'}:
        raise ValueError('Incomplete diagnostic')
    snapshots=rsc(b'\n'.join(b'T733 WPSS05 '+s for s in lines))
    if any(not s['gpu_pattern'] for s in snapshots[::2]):
        raise ValueError('Unexpected GPU slot')
    db,rows={},{}
    for line in lines:
        if line.startswith(b'db='):
            m=re.fullmatch(rb'db=([012]) groups=(\d+) entries=(\d+) rows=(\d+) seen=([0-9a-f]+) dup=([0-9a-f]+) group=([0-9a-f]+) type=([0-9a-f]+) low=([0-9a-f]+) alias=([0-9a-f]+)',line)
            if not m or int(m[1]) in db:raise ValueError('Invalid summary')
            db[int(m[1])]=tuple(int(v,10 if j<3 else 16) for j,v in enumerate(m.groups()[1:]))
        elif line.startswith(b'row='):
            m=re.fullmatch(rb'row=([012]) seq=(\d+) smpb=([1-9]) group=(\d+) index=(\d+) addr=([0-9a-f]{1,8})',line)
            if not m:raise ValueError('Invalid record')
            key=int(m[1]),int(m[2])
            if key in rows:raise ValueError('Conflicting record')
            rows[key]=(int(m[3]),int(m[4]),int(m[5]),int(m[6],16))
    if len(db)!=3 or len(set(db.values()))!=1:raise ValueError('Unstable CMD DB')
    groups,entries,n,*expected=db[0]
    if not 1<=groups<=8 or not 1<=n<=16 or len(rows)!=3*n:raise ValueError('Bad table size')
    seen=dup=group=kind=low=alias=0
    records=[]
    for i in range(n):
        row=rows.get((0,i))
        if not row or any(rows.get((k,i))!=row for k in (1,2)):raise ValueError('Unstable record')
        r,g,j,a=row
        if not 1<=g<=65535 or j>=5456 or (g==4 and j>=entries):raise ValueError('Invalid group or index')
        bit=1<<r
        dup|=seen&bit
        seen|=bit
        if g!=4:group|=bit
        if (a>>16)&7!=4:kind|=bit
        if a&3:low|=bit
        for old in records:
            if old[3]==a:alias|=bit|(1<<old[0])
        records.append(row)
    if [seen,dup,group,kind,low,alias]!=expected:raise ValueError('Inconsistent bit masks')
    resolved={}
    for rail in (1,7,8):
        values={a for r,g,j,a in records if r==rail}
        if len(values)==1 and not ((group|kind|low)&(1<<rail)):
            resolved[rail]=values.pop()
    conflicts={r for r,_,_,a in records if any(k!=r and b==a for k,_,_,b in records)}
    valid=len(resolved)==3 and not conflicts.intersection(resolved)
    return dict(unique_bindings={r:hex(a) for r,a in resolved.items()} if valid else {},
                groups=groups,entries=entries,records=[(r,g,i,hex(a)) for r,g,i,a in records],
                missing=hex(0x182&~seen),duplicates=hex(dup),wrong_group=hex(group),
                wrong_type=hex(kind),low_bits=hex(low),aliases=hex(alias))

if __name__=='__main__':
    print(check(Path(sys.argv[1]).read_bytes()))
