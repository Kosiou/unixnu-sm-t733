"""Decode non-address summaries only. Never assign an SMMU bank from this report."""
import re
def check(data):
    prefix=b'T733 WPSS25 '
    if data.count(prefix)!=1 or re.search(rb'T733 WPSS(?!25 )[0-9]+ ',data):
        raise ValueError('Mixed or missing WPSS25 reports')
    m=re.search(prefix+rb'audit=0 samples=3 active=(0|[1-9][0-9]{0,3}) dpu=([01]) layout=([1-9][0-9]{0,7}) shape=(0|[1-9][0-9]{0,7}) cable=([0-3])(?=[\r\n\0])',data)
    if not m:raise ValueError('Incomplete, unstable or failed WPSS25 audit')
    active,dpu,layout,shape,cable=map(int,m.groups())
    if active>=1024 or (dpu and not active&16) or layout>=1<<24 or not layout&(1<<18) or shape>=1<<24:
        raise ValueError('Inconsistent WPSS25 summary')
    roots=[shape>>(4*i)&15 for i in range(6)]
    equal=layout>>18
    for i,r in enumerate(roots):
        if r>9 or ((equal>>i)&1 and r!=roots[0]) or (r in (0,1) and r==roots[0] and not (equal>>i)&1):
            raise ValueError('Contradictory WPSS25 root classification')
    return dict(samples=3,active=[i for i in range(10) if active>>i&1],display_match=bool(dpu),
                fields=[layout>>(6*i)&63 for i in range(3)],equal=equal,classes=roots,cable=cable)
