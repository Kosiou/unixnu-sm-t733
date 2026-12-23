"""Boot-local evidence only. Never infer an active radio from a bank test."""
import re
import report25
def check(data,*,waiting=False):
    tag=b'T733 WPSS28 '
    if re.search(rb'T733 WPSS(?!28 )[0-9]+ ',data) or data.count(tag)>2:
        raise ValueError('Mixed or repeated bank reports')
    lines=re.findall(tag+rb'([^\r\n\0]*)(?=[\r\n\0])',data)
    if not lines:
        if waiting:return None
        raise ValueError('Missing WPSS28 audit')
    expected=b'audit=0 samples=3 active=16 dpu=1 layout=312076 shape=10066329 cable=0'
    if lines[0]!=expected:raise ValueError('Unexpected WPSS28 baseline')
    if len(lines)==1 and waiting:return None
    if lines[1:]!=[b'bank=0 detail=0'] or data.count(tag)!=2:
        raise ValueError('Bank preparation, attach, detach or retirement not verified')
    if b'T733 DPU surface: ready CB4 ' not in data[:data.index(tag)]:
        raise ValueError('No prior display handoff')
    return dict(**report25.check(b'T733 WPSS25 '+expected+b'\n'),bank_retired=True)
