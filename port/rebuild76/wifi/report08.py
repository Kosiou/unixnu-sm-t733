"""Verify a successful WPSS08 through WPSS13 or WPSS17/18/19/20 capture. Only read driver status lines."""
from pathlib import Path
import re,sys
from report07 import verify_steps

def check(data,version=8):
    if version not in (8,9,10,11,12,13,17,18,19,20):
        raise ValueError('Expected WPSS08 through WPSS13 or WPSS17/18/19/20')
    marker=f'T733 WPSS{version:02d} '.encode()
    if any(token in data for token in (b'panic(cpu',b'persistent store refused',b'Data refused')):
        raise ValueError('Boot failure')
    lines=re.findall(marker+rb'([A-Za-z0-9 =,/_-]+)(?=[\r\n\0])', data)
    def one(prefix):
        hits={line for line in lines if line.startswith(prefix)}
        if len(hits)!=1:
            raise ValueError(f'Missing or conflicting WPSS{version:02d} record {prefix!r}')
        return hits.pop()
    for expect in (b'link=0 verified=340 notified=1',b'gpu=7 zap=6',
                   b'safe=1 on=1 raised=1 init=1 started=1 stopped=1 restored=1 off=1 gpu=1',
                   b'stage=observe valid=1 reserved=1 copied=1 retry=0 cycle=1',b'done=1'):
        if one(expect.split(b'=')[0]+b'=')!=expect:
            raise ValueError(f'Unconfirmed {expect!r}')
    if not re.fullmatch(rb'power=1 slot=1 prior=2,2,3 mailbox=[1-9][0-9]*',one(b'power=')):
        raise ValueError('Invalid power baseline')
    expected=[]
    counts={}
    for op in (b'1',b'2',b'5',b'6'):
        expected.append(b'PAS begin='+op)
        if version>=9:
            record=one(b'SCM op='+op+b' ')
            m=re.fullmatch(rb'SCM op='+op+rb' resumes=(\d+) busy_retries=(\d+) pending=0',record)
            if not m or int(m[1])>4096 or int(m[2])>20:
                raise ValueError('Invalid SCM continuation or retry status')
            counts[int(op)]=dict(resumes=int(m[1]),busy_retries=int(m[2]))
            expected.append(record)
        expected.append(b'PAS op='+op+b' transport=0 rc=0')
    pas=list(dict.fromkeys(x for x in lines if x.startswith((b'PAS ',b'SCM '))))
    if pas!=expected:
        raise ValueError('Invalid PAS sequence or result')
    m=re.fullmatch(rb'samples=(\d+) responded=1 queues=1 ready=1 fault=0 queued=(\d+)',one(b'samples='))
    if not m or not 2<=int(m[1])<=200:
        raise ValueError('No stable peer and queue observations')
    report=dict(samples=int(m[1]),max_queued=int(m[2]),rails=verify_steps(one))

    if version>=10:
        g=re.fullmatch(rb'glink reason=(ipcrtr|negotiated|ack) cmd=0 version=1 features=([0-9a-f]{1,8}) selected=([01]) sent=1 ack=1 drained=1 failed=0',one(b'glink '))
        c=re.fullmatch(rb'channels opens=([0-8]) ipcrtr=([01]) cid=([0-9]{1,5}) tail=(8|16) head=16',one(b'channels '))
        if not g or not c or int(g[2],16)&1!=int(g[3]):
            raise ValueError('Unconfirmed GLINK negotiation')
        opened,ipcrtr,cid,tail=map(int,c.groups())
        if (bool(ipcrtr)!=(g[1]==b'ipcrtr') or bool(cid)!=bool(ipcrtr)
            or cid>65535 or (ipcrtr and not opened) or (tail==8 and not opened)
            or report['max_queued']<max(8,16*opened+8*(tail==8))
            or report['max_queued']%8 or report['max_queued']>=16384):
            raise ValueError('Invalid channel observation')
        report['glink']=dict(version=1,features=int(g[2],16),selected=int(g[3]),
                             opens=opened,ipcrtr=bool(ipcrtr),cid=cid)
    if version>=11:
        ch=re.fullmatch(rb'ipcrtr reason=ok open=1 offered=1 available=1 request=([01]) grant=([01]) skipped=([0-7]) last=(\d+) packets=(\d+) tx=(\d+) failed=0',one(b'ipcrtr '))
        qr=re.fullmatch(rb'qrtr sent=1 received=1 complete=1 drained=1 version=([13]) node=(\d+)',one(b'qrtr '))
        if not ch or not qr or not ipcrtr or not report['glink']['selected']:
            raise ValueError('Unconfirmed IPCRTR handshake')
        requested,grant,skipped,last,packets,tx=map(int,ch.groups())
        proto,node=map(int,qr.groups())
        if (requested!=grant or skipped<opened-1 or not 5+skipped<=packets<=(192 if version>=13 else 96) or last>15
                or (version==11 and tx not in (120+8*requested,144+8*requested))
                or node==1 or node>=(65535 if proto==3 else 0xffffffff)):
            raise ValueError('Invalid QRTR counters or peer')
        report['qrtr']=dict(version=proto,node=node,packets=packets,tx=tx,other_requests=skipped)
    if version>=12:
        adv=re.fullmatch(rb'service adverts=(\d+) seen=(\d+) instance=769 port=(\d+) rx=(\d+) type=(\d+) free=(\d+)',one(b'service '))
        qmi=re.fullmatch(rb'qmi sent=4 replies=4 acks=(\d+) resumed=(\d+) indications=(\d+) last=76 err=0 status=(\d+) ready=1',one(b'qmi '))
        target=re.fullmatch(rb'target fields=([1357]) chip=(\d+) board=(\d+) soc=(\d+) bar=1 size=(\d+)',one(b'target '))
        if not adv or not qmi or not target: raise ValueError('Missing WLFW discovery, QMI exchange or target metadata')
        adverts,hits,port,rx,kind,free=map(int,adv.groups())
        if free>(64 if version>=17 else 8):raise ValueError('Excess remote buffers')
        acks,resumed,notices,status=map(int,qmi.groups())
        fields,chip,board,soc,size=map(int,target.groups())
        # OPEN / intent / HELLO / RX_DONE = 152, four QMI requests = 272.
        # One optional 24-byte intent reply and one optional 8-byte intent request.
        minimum=152+272+8*(rx+requested)+72*resumed
        allowed=(minimum,minimum+24)
        if version>=13:
            reuse=re.fullmatch(rb'reuse count=(\d+) last=(\d+) max=(\d+)',one(b'reuse '))
            if not reuse:raise ValueError('Missing intent reuse diagnostics')
            requests,final,largest=map(int,reuse.groups())
            if requests>64 or (requests and not 0<final<=largest<=2048) or (not requests and (final or largest)):
                raise ValueError('Invalid intent reuse counts')
            if packets<rx+acks+5+skipped+requests:raise ValueError('Inconsistent intent count')
            allowed=(minimum+8*requests,)
            report['reuse']=requests
            # The command DB check is separate from QMI success. Never imply
            # that radio power is available because a control transaction passed.
            power=re.fullmatch(rb'vrm valid=([01]) xo=([0-9a-f]+) cx=([0-9a-f]+) rf=([0-9a-f]+)',one(b'vrm '))
            groups=re.fullmatch(rb'resources groups=(\d+) count=(\d+) seen=(\d+) invalid=(\d+) smpb=([0-9a-f]+)',one(b'resources '))
            if not power or not groups:raise ValueError('Missing resource diagnostics')
            addrs=[int(v,16) for v in power.groups()[1:]]
            known=power[1]==b'1'
            if known and (groups[3],groups[4])!=(b'7',b'0'):
                raise ValueError('Incomplete VRM resources')
            if known and (len(set(addrs))!=3 or any(a&3 or (a>>16)&7!=4 for a in addrs)):
                raise ValueError('Invalid VRM address')
            if not known and any(addrs):raise ValueError('Unverified VRM address')
            report['vrm_identified']=known
            if version>=17:
                if not known or groups.groups()!=(b'4',b'66',b'7',b'0',b'186') or addrs!=[0x40000,0x40100,0x40200]:
                    raise ValueError('Unexpected T733 resource table')
                cap=re.fullmatch(rb'caps cpr=([01]) mv=(\d+) chain=([01]) streams=(\d+)',one(b'caps '))
                buf=re.fullmatch(rb'buffers need=6224 available=(\d+) smallest=(\d+)',one(b'buffers '))
                win=re.fullmatch(rb'window high=0 low=1642070016',one(b'window '))
                if not cap or not buf or not win or size!=2097152:raise ValueError('Incomplete capability report')
                voltage,mv,chain,streams=map(int,cap.groups())
                available,smallest=map(int,buf.groups())
                if ((not voltage and mv) or (not chain and streams) or max(mv,smallest)>0xffffffff or streams>2 or
                    available>free or (available and smallest<6224) or (not available and smallest)):
                    raise ValueError('Invalid capability or buffer count')
                report['capabilities']=dict(cpr_mv=mv if voltage else None,chain=streams if chain else None,
                                            buffers=free,large=available,smallest=smallest)
        if version>=18:
            if version>=19 and one(b'reject ')!=b'reject type=0 length=0 tag=0 msg=0 result=0 code=0':
                raise ValueError('RegDB peer reply rejected')
            resumes=int(version==18)
            segments=4
            file_wire=24664
            events=0
            if version==20:
                segments=14
                file_wire=85528
                bdf=re.fullmatch(rb'bdf bytes=59900 ready=(\d+) init=(\d+) cal=(\d+) msa=(\d+) pins=(\d+)',one(b'bdf '))
                if not bdf or max(map(int,bdf.groups()))>32:
                    raise ValueError('Incomplete board file or invalid event count')
                counters=dict(zip(('ready','init','cal','msa','pins'),map(int,bdf.groups())))
                idle=re.fullmatch(rb'after_bdf idle=(\d+) end=1',one(b'after_bdf '))
                if not idle or int(idle[1])>40 or (not counters['init'] and int(idle[1])!=40):
                    raise ValueError('Missing board observation window')
                events=sum(counters.values())
                report['bdf']=dict(payload=59900,events=counters)
            tcs=re.fullmatch(rb'tcs stable=1 hits=(\d+) peak=(\d+) offset=(\d+) ties=1',one(b'tcs '))
            db=re.fullmatch(rb'regdb sent='+str(segments).encode()+rb' ack=(\d+) replies='+str(segments).encode()+rb' rxflow='+str(resumes).encode()+rb' txflow=(\d+) bytes=(\d+) payload=24278 complete=1',one(b'regdb '))
            if not tcs or not db:raise ValueError('Unconfirmed TCS or RegDB transfer')
            matches,peak,offset=map(int,tcs.groups())
            delivered,flow,wire=map(int,db.groups())
            if (not 1<=matches<=40 or not 0<peak<=0xffffffff or
                    offset not in {i*200+j*16+4 for i in range(8) for j in range(5)} or
                    (port,chip,board,fields,notices,status,resumed,voltage,mv,chain)!=(10,1,255,5,0,0,0,1,949,0)
                    or not available or flow>segments+events or delivered!=segments+flow or wire!=file_wire+72*flow or
                    packets<rx+acks+5+skipped+requests+segments+events+resumes+delivered):
                raise ValueError('Inconsistent TCS, firmware, flow or completion counts')
            allowed=(allowed[0]+wire+(segments+events+resumes)*8,)
            report['regdb']=dict(matches=matches,peak=peak,offset=offset,tx_flow=flow,wire=wire,payload=24278)
        if (node!=13 or port==65535 or not 0<port<0xfffffffe or not 1<=hits<=adverts
                or rx<adverts+4+notices or packets<rx+acks+5+skipped or acks!=4+resumed
                or tx not in allowed or not 0x200000<=size<=0xffffffff or (not fields&2 and board!=255)
                or kind not in (1,2,4,5,6,9) or max(chip,board,soc,status)>0xffffffff):
            raise ValueError('Invalid WLFW transport or response counters')
        report['wlfw']=dict(adverts=adverts,port=port,chip=chip,board=board,board_reported=bool(fields&2),soc=soc,bar_bytes=size,
                             replies=4,acks=acks,indications=notices)
    if counts:
        report['scm']=counts
    return report

if __name__=='__main__':
    print(check(Path(sys.argv[1]).read_bytes(),int(sys.argv[2]) if len(sys.argv)>2 else 8))
