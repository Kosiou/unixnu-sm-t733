"""Accept one complete board preflight. Do not infer a BDF variant from cable levels."""
import re
def check(data):
    prefix=b'T733 WPSS23 '
    if data.count(prefix)!=1 or re.search(rb'T733 WPSS(?!23 )[0-9]+ ',data):
        raise ValueError('Mixed or missing WPSS23 reports')
    m=re.search(prefix+rb'bank-check=0 samples=3 cable=([0-3])(?=[\r\n\0])',data)
    if not m:
        raise ValueError('Incomplete or failed bank and cable observations')
    return dict(samples=3,bank_idle=True,cable=int(m[1]))
