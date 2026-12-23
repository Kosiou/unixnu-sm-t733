"""Audit launch conditions and interface keys against the local 21H461 system."""
from pathlib import Path
import tempfile,os,plistlib,subprocess as sp,hashlib,json,struct
from wlan_adt import ROOT
if not __debug__:raise SystemExit('assertions required')
os.umask(0o077)
build=ROOT/'device/build'
dmg=build/'work/ipsw/21H461/044-76040-038.dmg'
job='System/Library/LaunchDaemons/com.apple.wifid.plist'
ip='System/Library/SystemConfiguration/IPConfiguration.bundle/IPConfiguration'
ipinfo=str(Path(ip).with_name('Info.plist'))
configjob='System/Library/LaunchDaemons/com.apple.configd.plist'
files={
 configjob:'41fd247fa08f3fc4df240fdeb09ce903737c164c5a80ad5c6434b501f6b92e6e',
 ipinfo:'c1ef431b08e2b05c11c0c29c50818a353055b6413d3ebbab46bc4d87fb155a15',
 job:'024d445fb1a1a214f6383202263508351faed0ae08cb7ffa1d59ab6692923cd5',
 ip:'81f49916cc49ed9c92f7139114760ba5cf1f507e7369b5a6cf2a601e0b05825e',
 'usr/libexec/configd':'5be72f8ab196f6ff1403d961b4b4e732cd89a73eac3ee33c8fb45d8499290fb5',
 'usr/sbin/wifid':'0975e378998e650d4f9053dc7946e6dce6b6c404cd0f9a297bf65fef505de336'}
with tempfile.TemporaryDirectory() as d:
    sp.run(['7z','x','-o'+d,dmg,*files],check=True,stdout=sp.DEVNULL,timeout=120)
    data={k:(Path(d)/k).read_bytes() for k in files}
for name,digest in files.items():assert hashlib.sha256(data[name]).hexdigest()==digest
plist=plistlib.loads(data[job])
assert plist['Program']=='/usr/sbin/wifid' and not plist['Disabled'] and plist['RunAtLoad']
assert plist['_LimitLoadToDeviceTree']==['wlan','marconi-wifi']
print('PASS 21H461 stock wifid launch device-tree list')
cfg=plistlib.loads(data[configjob])
plugin=plistlib.loads(data[ipinfo])
assert cfg['ProgramArguments']==['/usr/libexec/configd']
assert plugin['CFBundleIdentifier']=='com.apple.SystemConfiguration.IPConfiguration'
for item in (cfg,plugin):assert 'com.apple.network.IPConfiguration' in item['MachServices']

def labels(raw):
    """Read declared IDs and XML entitlements in these exact images. No trust decision."""
    assert raw[:4]==b'\xcf\xfa\xed\xfe'
    pos=32
    for _ in range(struct.unpack_from('<I',raw,16)[0]):
        cmd,n=struct.unpack_from('<II',raw,pos)
        if cmd==0x1d:
            start,size=struct.unpack_from('<II',raw,pos+8)
            sig=raw[start:start+size]
            break
        pos+=n
    else:raise ValueError('No code signature metadata')
    magic,length,count=struct.unpack_from('>III',sig)
    assert magic==0xfade0cc0 and length<=len(sig)
    blobs={}
    for i in range(count):
        kind,offset=struct.unpack_from('>II',sig,12+8*i)
        tag,n=struct.unpack_from('>II',sig,offset)
        assert offset+n<=length and kind not in blobs
        blobs[kind]=(tag,sig[offset:offset+n])
    assert blobs[0][0]==0xfade0c02 and blobs[5][0]==0xfade7171
    code=blobs[0][1]
    start=struct.unpack_from('>I',code,20)[0]
    return code[start:code.index(b'\0',start)].decode('ascii'),plistlib.loads(blobs[5][1][8:])

for path,want in [('usr/sbin/wifid','com.apple.wifi.manager'),('usr/libexec/configd','com.apple.configd')]:
    identifier,permissions=labels(data[path])
    assert identifier==want and permissions['com.apple.wifi.manager-access'] is True
    if path=='usr/libexec/configd':
        assert permissions['com.apple.private.corewifi'] is True
# MOVZ W1, type and BL to the matched Apple80211Get/CopyValue stubs.
for at,call,kind,stub in ((0x30d2c,0x30d3c,1,0x5a460),(0x30d50,0x30d5c,9,0x5a460),
                          (0x30e14,0x30e1c,2,0x5a454),(0x30fd4,0x30fe4,387,0x5a460)):
    assert struct.unpack_from('<I',data[ip],at)[0]==0x52800001+(kind<<5)
    assert struct.unpack_from('<I',data[ip],call)[0]==0x94000000+((stub-call)>>2)
print('PASS 21H461 declared Wi-Fi clients and IPConfiguration requests 1, 9, 2 and optional 387')
for name in [ip,'usr/sbin/wifid']:
    for key in (b'IOInterfaceName',b'IO80211InterfaceRole',b'Infrastructure'):
        assert key+b'\0' in data[name],(name,key)
for key in (b'IOInterfaceNamePrefix',b'IONetworkInterface',b'IOInterfaceUnit',b'IOBuiltin'):
    assert key+b'\0' in data['usr/libexec/configd']
path,=(build/'rebuild76').glob('gts*/*/gts*/kernel/kernel.json')
meta=json.loads(path.read_text())
segment,=[s for s in meta['coalesced_segments'] if s['name']=='__PRELINK_TEXT']
network,=[e for e in meta['extents'] if e['module']=='com.apple.iokit.IONetworkingFamily' and e['segment']=='__TEXT']
with path.with_name('kernel.macho').open('rb') as f:
    f.seek(segment['fileoff']+network['va']-segment['va'])
    text=f.read(network['size'])
for key in (b'IONetworkInterface',b'IONetworkController',b'IOEthernetController'):
    assert b'site.'+key+b'\0' in text
assert b'IO80211Controller\0' not in text
print('PASS local IPConfiguration/wifid property names and configd network class references, no runtime discovery claim')
