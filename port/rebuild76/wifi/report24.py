"""WPSS24 read-only survey. No report grants a mapping or chooses a board."""
import re
def check(data):
    prefix=b'T733 WPSS24 '
    if data.count(prefix)!=1 or re.search(rb'T733 WPSS(?!24 )[0-9]+ ',data):
        raise ValueError('Mixed or missing WPSS24 reports')
    m=re.search(prefix+rb'survey=0 samples=3 classes=(0|[1-9][0-9]{0,3}) va64=([0-7]) cable=([0-3])(?=[\r\n\0])',data)
    if not m:raise ValueError('Incomplete, unstable or failed bank or cable survey')
    bits=int(m[1])
    roots=tuple((bits>>(2*n))&3 for n in range(6))
    if bits>=4096 or 3 in roots:raise ValueError('Invalid root classes')
    return dict(samples=3,roots=[roots[i:i+2] for i in (0,2,4)],width_mask=int(m[2]),cable=int(m[3]))
