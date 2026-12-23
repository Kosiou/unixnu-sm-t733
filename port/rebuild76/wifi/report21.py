"""Validate the read-only T733 survey. No assumption that a free slot is safe to claim."""
import re
def check(data):
    rows=re.findall(rb'T733 WPSS21 ([^\r\n\0]+)(?=[\r\n\0])',data)
    def get(key,pattern):
        lines={x for x in rows if x.startswith(key)}
        if len(lines)!=1:raise ValueError('Missing or conflicting '+key.decode())
        m=re.fullmatch(pattern,lines.pop())
        if not m:raise ValueError('Invalid '+key.decode())
        return m.groups()
    get(b'codec=',rb'codec=1')
    get(b'done=',rb'done=1')
    a=get(b'slots=',rb'slots=(\d+) banks=(\d+) pages=(\d+) empty=(\d+) used=(\d+) invalid=0')
    slots,banks,pages,empty,used=map(int,a)
    if not (0<slots<=128 and 2<=banks<=128 and pages in (2,4,8,16,32,64,128)
            and 0<=empty<=slots-2 and 0<=used<=min(slots-empty,banks)):raise ValueError('geometry')
    b=get(b'wlan=',rb'wlan=([0-3]) wide=0 usb=1 ufs=1 dpu=(\d+) slot=(\d+),(\d+) route=([0-9a-f]{1,8}),([0-9a-f]{1,8})')
    mask,dpu,i,j=map(int,b[:4])
    if dpu>1:raise ValueError('display sharing')
    for bit,slot,route in zip((1,2),(i,j),b[4:]):
        if mask&bit:
            if slot>=slots or route==b'ffffffff':raise ValueError('invalid stream')
        elif slot!=255 or route!=b'ffffffff':raise ValueError('unexpected stream')
    if i==j and b[4]!=b[5]:raise ValueError('different routes for one stream')
    c=get(b'cable ',rb'cable cfg=([0-9a-f]{1,8}),([0-9a-f]{1,8}) levels=([0-3]) samples=3')
    inputs=all(not int(v,16)&((15<<2)|(1<<9)) for v in c[:2])
    return dict(slots=slots,banks=banks,empty=empty,used=used,wlan_mask=mask,
                pins_input=inputs,levels=int(c[2]) if inputs else None)
