from pathlib import Path
from hashlib import sha256
import struct,sys,json
def check(f):
 d=f.read_bytes()
 assert struct.unpack_from('<III',d)==(0xfeedfacf,0x100000c,0)
 off=32;sigs=[]
 for _ in range(struct.unpack_from('<I',d,16)[0]):
  typ,size=struct.unpack_from('<II',d,off)
  if typ==0x1d:sigs.append(struct.unpack_from('<II',d,off+8))
  off+=size
 [(start,n)]=sigs
 s=d[start:start+n]
 magic,length,num=struct.unpack_from('>III',s)
 assert magic==0xfade0cc0 and length<=len(s)
 slots={}
 for i in range(num):
  key,pos=struct.unpack_from('>II',s,12+8*i)
  sz=struct.unpack_from('>I',s,pos+4)[0]
  assert pos+sz<=length
  slots[key]=s[pos:pos+sz]
 cd=slots[0]
 magic,size,version,flags,h,ident,ns,count,limit,hs,ht,platform,pg=struct.unpack_from('>9I4B',cd)
 assert magic==0xfade0c02 and flags&2 and hs==32 and ht==2 and pg==12
 assert limit==start and count==(limit+4095)//4096 and h+32*count==len(cd)
 for i in range(count):assert sha256(d[i*4096:min(limit,(i+1)*4096)]).digest()==cd[h+i*32:h+i*32+32]
 if f.name=='NativeAdrenoMetal':
  slots[1]=(f.parent/'Info.plist').read_bytes()
  slots[3]=(f.parent/'_CodeSignature/CodeResources').read_bytes()
  assert ns>=3
 for i in range(1,ns+1):
  assert cd[h-32*i:h-32*(i-1)]==(sha256(slots[i]).digest() if i in slots else bytes(32)),i
 print(f.name,'verified pages',count,'id',cd[ident:].split(bytes(1))[0].decode())
 return sha256(cd).hexdigest()[:40]
if __name__=='__main__':
 for path in sys.argv[1:]:print(check(Path(path)))
