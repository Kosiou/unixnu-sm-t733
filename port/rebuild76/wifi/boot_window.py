from radio_versions import TAGS, RADIO
import struct
def validate_header(block):
    if len(block)!=4096:raise ValueError('Incomplete log header')
    h=struct.unpack_from('<8sIIQQ8I6I32s',block)
    if (h[:3]!=(b'SHLOG001',1,120) or h[4:8]!=(31091707,8192,1,32)
            or h[8]>131072 or h[9:12]!=(33,16,509)):
        raise ValueError('No verified SHLOG001 header, stopped')
    return h[3],h[-1].split(b'\0')[0].decode('ascii')

def audit_slots(window,expected_id,expected_tag):
    """Validate consistency of the fixed slot ring before inferring boot progress.

    Only the header and optional panic block carry a boot ID. Ring entries
    instead carry a sequence, uptime and build tag. Reject stale/mixed data.
    """
    import re
    if len(window)!=32*1024*1024:raise ValueError('incomplete window')
    boot_id,tag=validate_header(window[:4096])
    if not expected_id or expected_id!=boot_id or tag!=expected_tag:
        raise ValueError('different boot')
    h=struct.unpack_from('<8sIIQQ8I6I32s',window)
    count,uptime,rounds,errors,initial,current,state=h[12:19]
    if errors or initial or current or state!=2 or not count or rounds!=count:
        raise ValueError('unreliable log writes or GPT')
    prior=0
    content=[]
    for i in range(max(0,count-509),count):
        pos=4096*(33+(i%509)*16)
        slot=window[pos:pos+65536].split(b'\0',1)[0]
        head=re.match(rb'#slot ([0-9]{1,10}) t=([0-9]{1,10})s tag=([^\r\n]{1,31})\n\[console\]\n',slot)
        if not head or int(head[1])!=i or head[3]!=tag.encode():
            raise ValueError('mixed log slots')
        when=int(head[2])
        if when<prior or when>uptime:raise ValueError('invalid slot time')
        prior=when
        content.append(slot[head.end():])
    if prior!=uptime:raise ValueError('last slot time mismatch')
    combined=b''.join(content)
    # Do not log the raw panic, pointers or arbitrary device output.
    panic=window[-4096:]
    same=panic[:8]==b'T733PAN1' and struct.unpack_from('<Q',panic,8)[0]==boot_id
    result={'same_boot_panic':same,'seconds':uptime,'complete_slots':min(count,509),
            'codec':b'T733 WPSS21 codec=1' in combined,
            'sampled':b'T733 WPSS21 slots=' in combined,
            'completed':b'T733 WPSS21 done=1' in combined,
            'data_mounted':b'disk1s1 mount-complete volume Data' in combined,
            'desktop_started':bool(re.search(rb'exec-success pid=[0-9]+ name=SpringBoard\b',combined))}
    if tag in {'76b-'+t for t in TAGS[2:]}:
        for name in ('codec','sampled','completed'):del result[name]
        marker=b'T733 WLAN ' if int(tag[-2:]) in RADIO else b'T733 '+tag[4:].upper().encode()+b' '
        result['reported']=marker in combined
        result['usb_seen']=b'NativeUsbDebug: SID=' in combined
        if same:result['panic_mentions_survey']=marker in panic
        if int(tag[-2:])>=32:
            from review_shutdown import bootlog_drain,init_sigbus,inspect
            # The record precedes the last bounded copy, which may span
            # multiple slots. A valid record alone does not prove a sync.
            drain=bootlog_drain(combined)
            if drain is not None:
                if not drain['consistent'] or drain['failed'] or drain['slots']>=count:
                    raise ValueError('inconsistent BootLog drain and committed slots')
                result['drain_slots']=count-drain['slots']
            # Never use a previous boot's panic or the unbounded tail of
            # an overwritten slot to assign a failure to the current boot.
            if same:
                result['panic_init_sigbus']=init_sigbus(panic[16:].split(b'\0',1)[0])
            if b'vfs_unmountall(' in combined:
                result['shutdown']=inspect(combined)
        return result
    if same:
        result['panic_mentions_survey']=b'BusSurvey' in panic or b'T733 WPSS21' in panic
    return result
