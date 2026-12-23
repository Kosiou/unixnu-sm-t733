"""WPSS26 diagnostics, no MMIO write or radio handoff."""
import re
import report25
def check(data,*,waiting=False):
    prefix=b'T733 WPSS26 '
    if re.search(rb'T733 WPSS(?!26 )[0-9]+ ',data):
        raise ValueError('Mixed WPSS versions')
    complete=re.findall(rb'T733 WPSS26 ([^\r\n\0]*)(?=[\r\n\0])',data)
    if len(complete)>2 or data.count(prefix)>2:raise ValueError('Repeated WPSS26 report')
    if not complete:
        if waiting:return None
        raise ValueError('Missing audit')
    result=report25.check(b'T733 WPSS25 '+complete[0]+b'\n')
    if result['active']!=[4] or not result['display_match']:raise ValueError('Unexpected active contexts')
    if waiting and len(complete)==1:return None
    if complete[1:]!=[b'dma=0'] or data.count(prefix)!=2:
        raise ValueError('Incomplete DMA table check or release')
    if b'T733 DPU surface: ready CB4 ' not in data:
        if waiting:return None
        raise ValueError('Missing DPU handoff')
    result['dma_discarded']=True
    return result
