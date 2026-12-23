"""One read-only snapshot from the current test entry. No addresses or network names."""
import fcntl
import json
import os
from pathlib import Path
import re
import subprocess as sp
import sys
import time
from radio_versions import TAG


FIELDS = (
    ('api', 'get set denied scan result join unsupported last cfgcaps cfgreads'),
    ('selection', 'attempts stage error leaves lastset matched eligible restricted'),
    ('radio', 'channel failed auth denied timeout assoc refused expired ready lost'),
    ('feedback', 'missed expired acked unconfirmed noack freed'),
    ('scan', 'phase power busy channels stations rejected overflow error'),
    ('registry', 'stack queries interfaces controllers manager denied failed'),
    ('bsd', 'up running inet inet6 setflags setaddr media on off protoerr eventerr'),
    ('failures', 'output outerr transmit txerr input rxerr'),
    ('reason', 'txdown txbuf txother rxdown rxbuf rxinvalid rxother'),
    ('config', 'media early active failedget error'),
    ('dispatch', 'step unjoined scanning get383 set383 getother setother lastget lastset'),
    ('channels', 'ok failed error count low passive get51 set51 query command'),
    ('control', 'connected busy off failed scanerr leave leaveerr on down powerfail powererr'),
    ('notices', 'scan join link power posted failed error plans'),
    ('probe', 'seq gen changed leaving iferr checked addrerr local'),
    ('traffic', 'tx rx txfailed rxfailed'),
    ('address', 'association discover offer request ack nak arpout arpin'),
    ('refused', 'discover offer request ack nak arpout arpin'),
    ('queue', 'txdepth rxdepth txpeak rxpeak closed invalid full stale'),
    ('link', 'joined joining error carrier ipv4 tx rx dropped errors'),
)
QUEUE_DROPS = ('closed','invalid','full','stale')
END = rb'T733 ECM: alt=[0-9]+ filter=[0-9a-fA-F]+ tx=[0-9]+ rx=[0-9]+ dropped=[0-9]+(?=[\r\n\0])'


def parse(data, *, version=None, allow_unused=False):
    """The ECM summary ends the Wi-Fi part of a network command."""
    # A live response must have the exact field set for the running kernel.
    # Offline captures through WPSS42 have no per-association counters.
    address = version >= 43 if version is not None else b'T733 WIFI address ' in data
    roles = version >= 44 if version is not None else b' cfgrole=' in data
    feedback = version >= 45 if version is not None else b'T733 WIFI feedback ' in data
    queue = version >= 50 if version is not None else b'T733 WIFI queue ' in data
    dispatch = version >= 66 if version is not None else b'T733 WIFI dispatch ' in data
    channels = version >= 67 if version is not None else b'T733 WIFI channels ' in data
    control = version >= 69 if version is not None else b'T733 WIFI control ' in data
    schema = tuple(row for row in FIELDS
                   if (version != 39 or row[0] not in ('registry','bsd','failures'))
                   and (address or row[0] not in ('config', 'address'))
                   and (feedback or row[0] != 'feedback')
                   and (dispatch or row[0] != 'dispatch')
                   and (channels or row[0] != 'channels')
                   and (control or row[0] not in ('control','notices'))
                   and (queue or row[0] not in ('queue','reason','refused','probe','traffic')))
    if roles:
        schema = tuple((group, fields + ' cfgrole mgrrole' if group == 'config' else fields)
                       for group, fields in schema)
    if data.count(b'T733 ECM: alt=')>1 or data.count(b'T733 WIFI ')>len(FIELDS):
        raise ValueError('Ambiguous network snapshot')
    end = re.search(END, data)
    if not end:
        return None
    lines = re.findall(rb'T733 WIFI ([^\r\n\0]{1,239})(?=[\r\n\0])',data[:end.start()])
    if len(lines)!=len(schema) or data.count(b'T733 WIFI ')!=len(schema):
        raise ValueError('Incomplete network snapshot')
    result = {}
    for (group,fields),line in zip(schema,lines):
        parts = line.split(b' ')
        keys = fields.split()
        if parts[0]!=group.encode() or len(parts)!=1+len(keys):
            raise ValueError('Wrong network record')
        counters = result[group] = {}
        for key,part in zip(keys,parts[1:]):
            name,sep,number=part.partition(b'=')
            if not sep or name!=key.encode() or not re.fullmatch(rb'-?[0-9]{1,20}',number):
                raise ValueError('Malformed counter')
            n = int(number)
            if key in ('error','protoerr','eventerr','outerr','txerr','rxerr','iferr','addrerr',
                       'scanerr','leaveerr','powererr'):
                valid = -(1<<31)<=n<(1<<31)
            elif group in ('control','notices'):
                valid = 0<=n<(1<<32)
            elif key in ('power','busy','joined','joining','carrier','ipv4','stack','up','running','inet','inet6',
                         'changed','leaving','checked','local'):
                valid = n in (0,1)
            else:
                wide = (group in ('feedback','reason','traffic') or key in ('seq','gen') or
                        (group=='queue' and key in QUEUE_DROPS) or
                        key in ('tx','rx','dropped','errors','transmit','input'))
                bits = 64 if wide else 32
                valid = 0<=n<(1<<bits)
            if not valid:
                raise ValueError('Counter outside kernel field width')
            counters[key]=n
    api,scan,link = (result[k] for k in ('api','scan','link'))
    failures=result.get('failures')
    if failures and (failures['transmit']+failures['input'])%(1<<64)!=link['errors']:
        raise ValueError('Inconsistent handoff failure totals')
    if queue:
        q=result['queue']
        if not (q['txdepth']<=q['txpeak']<=64 and q['rxdepth']<=q['rxpeak']<=64):
            raise ValueError('Inconsistent network queue depths')
        if sum(q[key] for key in QUEUE_DROPS)%(1<<64)!=link['dropped']:
            raise ValueError('Inconsistent network queue drops')
        reasons=result['reason']
        for prefix,key in (('tx','transmit'),('rx','input')):
            if sum(v for k,v in reasons.items() if k.startswith(prefix))%(1<<64)!=failures[key]:
                raise ValueError('Inconsistent handoff error categories')
        if not address:
            raise ValueError('Missing address handoff counters')
        probe=result['probe']
        if ((probe['checked'] and probe['iferr']) or (probe['addrerr'] and not probe['checked']) or
                (probe['leaving'] and link['joining']) or
                (probe['checked'] and not probe['changed'] and not (
                    link['joined'] and link['carrier'] and scan['power'] and not scan['busy'])) or
                ((probe['local'] or link['ipv4']) and (
                    not probe['checked'] or probe['changed'] or probe['addrerr'] or probe['leaving']))):
            raise ValueError('Inconsistent interface address observation')
        traffic=result['traffic']
        if (traffic['tx']>link['tx'] or traffic['rx']>link['rx'] or
                traffic['txfailed']>failures['transmit'] or traffic['rxfailed']>failures['input'] or
                (not result['address']['association'] and any(traffic.values()))):
            raise ValueError('Inconsistent association handoff totals')
        refused=result['refused']
        sent=refused['discover']+refused['request']+refused['arpout']
        received=refused['offer']+refused['ack']+refused['nak']+refused['arpin']
        if sent>traffic['txfailed'] or received>traffic['rxfailed'] or (
                not result['address']['association'] and (sent or received)):
            raise ValueError('Inconsistent refused address handoff counts')
    if channels:
        plan = result['channels']
        # The three counts are from the same completed copyout. Scan state
        # and aggregate totals can change on other sockets during the dump.
        if (plan['count'] > 64 or max(plan['low'],plan['passive']) > plan['count'] or
                any(plan[key] in (51,383) or plan[key] > 1024 for key in ('query','command'))):
            raise ValueError('Inconsistent channel information')
    if dispatch:
        state = result['dispatch']
        cfg = result['config']
        # The GET, step and error come from one atomic observation. The
        # category counters may be advancing while the snapshot is copied.
        if (state['step'] > 6 or bool(state['step']) != bool(cfg['failedget']) or
                (state['step'] in (2, 3, 4) and cfg['error'] != 6) or
                (state['step'] in (3, 4, 5) and cfg['failedget'] not in (1, 2, 9)) or
                any(state[key] == 383 or state[key] > 1024 for key in ('lastget','lastset'))):
            raise ValueError('Invalid dispatch phase or request number')
    if address:
        config=result['config']
        if (config['failedget'] not in (0, 1, 2, 9, 12) or
                bool(config['failedget']) != bool(config['error'])):
            raise ValueError('Inconsistent configd failure')
        counts=result['address']
        sent=counts['discover']+counts['request']+counts['arpout']
        received=counts['offer']+counts['ack']+counts['nak']+counts['arpin']
        accepted=result.get('traffic',link)
        if sent>accepted['tx'] or received>accepted['rx'] or (
                not counts['association'] and (sent or received or link['carrier'])):
            raise ValueError('Inconsistent address handoff counts')
    selection=result['selection']
    if (selection['stage']>7 or selection['lastset']>1024 or selection['matched']>128 or
            selection['eligible']+selection['restricted']>selection['matched'] or
            (selection['stage']<6 and selection['matched']) or
            (selection['stage']==7 and not selection['eligible']) or
            (selection['stage'] in (0,7))!=(selection['error']==0)):
        raise ValueError('Inconsistent selection status')
    # The passive collector also records status on a board that never
    # started its radio. Only the offline status reader accepts that case.
    # A registry matching query can precede the lifetime of the driver.
    unused=(allow_unused and version is not None and version>=40 and not scan['phase'] and
            all(not n for group,values in result.items() for key,n in values.items()
                if (group,key)!=('registry','queries')))
    if ((scan['phase']!=4 and not unused) or scan['channels']>64 or scan['stations']>128 or api['last']>1024
            or (link['ipv4'] and not (link['joined'] and link['carrier']))):
        raise ValueError('Inconsistent Wi-Fi state')
    return result


def wait(receipt,cap,previous,tag,validate,timeout=6):
    if (not isinstance(receipt,dict) or receipt.get('ok') is not True or receipt.get('sent')!='network'
            or receipt.get('response_file')!=str(cap)):
        raise ValueError('Wrong command or capture')
    offset=receipt.get('offset')
    if type(offset)!=int or offset<len(previous):
        raise ValueError('Stale network response')
    deadline=time.monotonic()+timeout
    while time.monotonic()<deadline:
        data=cap.read_bytes()
        if not data.startswith(previous) or len(data)<offset or cap!=max(cap.parent.glob('t733-*.raw')):
            raise ValueError('USB capture changed')
        validate(data,tag)
        result=parse(data[offset:],version=int(tag[4:]))
        if result is not None:
            return result
        previous=data
        time.sleep(.1)
    raise TimeoutError('No complete network snapshot, command not repeated')


def query(cap,previous,tag,validate):
    validate(previous,tag)
    if tag!=TAG or cap.is_symlink() or cap!=max(cap.parent.glob('t733-*.raw')):
        raise ValueError('Expected latest active release')
    def command(name):
        return json.loads(sp.check_output(['bash','console.sh',name],timeout=6))
    host=command('host-status')
    if host.get('connected') is not True or host.get('file')!=str(cap):
        raise ValueError('Collector changed')
    result=wait(command('network'),cap,previous,tag,validate)
    end=command('host-status')
    if end.get('connected') is not True or end.get('file')!=str(cap) or end.get('pid')!=host.get('pid'):
        raise ValueError('Collector disconnected or changed')
    return result


if __name__=='__main__':
    import cycle
    if not __debug__ or len(sys.argv)!=1:
        raise SystemExit('usage: python3 -B rebuild76/wifi/wifi_status.py')
    os.chdir(cycle.ROOT)
    with open(cycle.__file__,'rb') as lock:
        fcntl.flock(lock,fcntl.LOCK_EX|fcntl.LOCK_NB)
        cap=max((cycle.ROOT/'logs/t733-console').glob('t733-*.raw'))
        if cap.stat().st_mtime_ns<(cycle.ROOT/'device/build'/TAG/'verified').stat().st_mtime_ns:
            raise ValueError('Stale capture')
        print(json.dumps(query(cap,cap.read_bytes(),TAG,cycle.validate)))
