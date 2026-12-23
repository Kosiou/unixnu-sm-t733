"""An exact restore is required. Root shape never authorizes a mapping."""
import re
def check(data):
    prefix=b'T733 WPSS27 '
    if data.count(prefix)!=1 or re.search(rb'T733 WPSS(?!27 )[0-9]+ ',data):
        raise ValueError('Mixed or missing WPSS27 reports')
    m=re.search(prefix+rb'format=0 samples=3 view=(0|[1-9][0-9]{0,2}) restored=1(?=[\r\n\0])',data)
    if not m or b'T733 DPU surface: ready CB4 ' not in data[:m.start()]:
        raise ValueError('Display handoff, reserved format check or exact restore not confirmed')
    n=int(m[1])
    roots=(n&15,n>>4)
    if max(roots)>9:raise ValueError('Invalid format classification')
    return dict(samples=3,view=roots,restored=True)
