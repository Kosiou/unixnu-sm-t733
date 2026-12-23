"""Inspect the local 21H461 IO80211 framework ABI. No network or device access."""
import hashlib,struct,subprocess as sp,os
from pathlib import Path
if not __debug__:raise SystemExit("Assertions required")
os.umask(0o077)
root=Path(__file__).resolve().parents[2]
dmg=root/'device/build/work/ipsw/21H461/044-76034-038.dmg'
name='System/Library/Caches/com.apple.dyld/dyld_shared_cache_arm64.29'
data=sp.check_output(['7z','x','-so',dmg,name],timeout=90)
assert hashlib.sha256(data).hexdigest()=='92b1729fd32631ed6f0140b7e64f44feea977b55486947f2a925b97ab14cd3e9'
off=0x1dfd7e000-struct.unpack_from('<Q',data,struct.unpack_from('<I',data,16)[0])[0]
code=data[off:off+0x4f000]
assert hashlib.sha256(code).hexdigest()=='24af1f6b2ce83b78babbb47139ab8436cbc5ded753309fa70ae75d8ed6d06a22'
assert b'/IO80211.framework/IO80211\0' in code
def insn(at):return struct.unpack_from('<I',code,at)[0]
def imm(at,register):
    v=insn(at)
    assert v&0xffe0001f==0x52800000+register
    return (v>>5)&65535
# MOVZ and stores into apple80211req on the two IOCTL paths.
assert imm(0x109a0,1)==imm(0x1abb4,20)==5520 and imm(0x1abac,11)==10 and insn(0x1ac00)==0xb81683b4
assert imm(0x1ad5c,8)==11 and imm(0x1ad64,8)==1228 and insn(0x1ad68)==0xb81683a8
assert imm(0x1ad7c,8)==1024 and insn(0x1ad78)==0xb91653fc and insn(0x1ad80)==0x792db7e8
assert imm(0x1c9c4,8)==20 and imm(0x1c9c8,9)==856 and insn(0x1c9d0)==0xb9021be9
# Validate the offsets of SSID length, BSSID, key length and cipher from SP+560.
for at,want in [(0x1c40c,12),(0x1c7c8,48),(0x1ddfc,60),(0x1ddd0,64)]:
    word=insn(at)
    assert word&0xffc003e0==0xb90003e0 and ((word>>10)&4095)*4-560==want
assert insn(0x1c434)==0x91004103 and insn(0x1ddd8)==0x910122a0
# In Apple80211AssociateAsync the default mode is 2. Open system
# authentication writes lower=1. WPA2-PSK writes upper=8 separately.
for at,reg,value,offset in [(0x1ca14,8,2,4),(0x1ce74,8,1,6),(0x1d32c,9,8,8)]:
    word=insn(at+4)
    assert imm(at,reg)==value and word&0xffc003ff==(0x790003e0|reg)
    assert ((word>>10)&4095)*2-560==offset
print('PASS 21H461 association mode default 2, lower and upper auth offsets')
print('PASS IO80211 21H461 request 5520, result 1228 (1024 IE), association 856')
# Apple80211Get/Set power use request 19. Trace its SET dispatch entry,
# version template, count slot, first state word and complete payload size.
assert imm(0x1a7fc,1)==imm(0x1a890,1)==19
assert insn(0x1fee0)==0xd00000c9 and insn(0x1fee4)==0x910a1929
assert 0x1fef8+4*struct.unpack_from('<H',code,0x39286+2*(19-1))[0]==0x21280
assert insn(0x21284)==0x900000c8 and insn(0x21288)==0x913ea108
assert struct.unpack_from('<4I',code,0x39fa8)==(1,0,0,0)
assert insn(0x212b8)==0xb27d0118 and insn(0x212ec)==0xb90067f6 and imm(0x212f0,8)==24
print('PASS IO80211 21H461 power type 19, version 1, count +4, states +8, length 24')
# Both Apple80211Disassociate and Apple80211DisassociateExt dispatch to
# Apple80211Set with type 22. The extended path can carry an 8-byte reason.
assert imm(0x1e4a8,1)==imm(0x262cc,1)==22
assert insn(0x1e4b8)==0x14000657 and insn(0x262dc)==0x97ffe6ce
assert imm(0x1e4b4,4)==0 and imm(0x262d8,4)==8
assert 0x1fef8+4*struct.unpack_from('<H',code,0x39286+2*(22-1))[0]==0x212f8
assert imm(0x21334,8)==8 and insn(0x21338)==0xb9204b88 and insn(0x2133c)==0xf9102b95
print('PASS 21H461 standard and extended disassociation use SET 22')
# The indirect GET helper has a second dispatch table. Type 13 returns
# its second word from a buffer, while types 15 and 21 use req_val.
assert insn(0x11b04)==0x90000149 and insn(0x11b08)==0x9104d129 and insn(0x11b0c)==0x1000008a
def getter(which):
    return 0x11b1c+4*struct.unpack_from('<H',code,0x39134+2*(which+1))[0]
assert getter(15)==getter(21)==0x11b1c
assert getter(13)==0x12f58 and imm(0x12f68,8)==8 and insn(0x12f84)==0xb94067e8
assert getter(12)==0x12eb0 and imm(0x12ec4,8)==16
assert getter(1)==0x12bb8 and imm(0x12bc4,8)==32
assert getter(2)==0x12bd8 and imm(0x12be4,8)==16
assert getter(9)==0x12e68 and imm(0x12e70,8)==6
# WithParams calls BindToInterface. Its IOCTL fallback asks for the
# 16-byte capability bitmap before any associated network queries.
assert insn(0x24414)==0x94000028 and imm(0x260b8,8)==12
assert insn(0x260c0)==0xb90023e8 and insn(0x260c4)==0xb9002bf6
assert imm(0x260d0,1)==0x69c9 and insn(0x260d4)==0x72b80501 and insn(0x260d8)==0x94004b16
assert getter(16)==getter(17)==0x121f0 and imm(0x12208,8)==52 and insn(0x122e4)==0x91003102
assert getter(19)==0x13024 and imm(0x13038,8)==24
assert getter(27)==0x120e0 and imm(0x120e4,22)==4824
assert getter(103)==0x14128 and imm(0x1412c,22)==1228
print('PASS IO80211 GET dispatch, capabilities 16, state 8, RSSI 52, power 24, channels 4824, current BSS 1228')
