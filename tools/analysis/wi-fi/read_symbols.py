import struct,ctypes,functools
from pathlib import Path
lib=ctypes.CDLL(str(Path('libzbm.so').absolute()))
decomp=lib.zbm_decompress
decomp.argtypes=[ctypes.c_void_p,ctypes.c_size_t,ctypes.c_void_p,ctypes.c_size_t,ctypes.POINTER(ctypes.c_size_t)]
decomp.restype=ctypes.c_int
file=Path('System/Library/Caches/com.apple.dyld/dyld_shared_cache_arm64.52.dyldlinkedit:com.apple.ResourceFork').open('rb')
@functools.lru_cache(16)
def block(i):
 file.seek(i*4)
 off,end=struct.unpack('<II',file.read(8))
 assert 0x608c<=off<end<=104857600*2 and end-off<70000
 file.seek(off);payload=file.read(end-off)
 assert payload[:4]==b'ZBM\t'
 dest=ctypes.create_string_buffer(65536);n=ctypes.c_size_t()
 ret=decomp(dest,65536,payload,len(payload),ctypes.byref(n))
 assert ret==0 and n.value==65536,(i,ret,n.value)
 return dest.raw
def read(off,n):
 return b''.join(block(i) for i in range(off//65536,(off+n-1)//65536+1))[off%65536:off%65536+n]
h=read(0,512);print(h[:16])
s=struct.unpack_from('<I',h,16)[0];assert struct.unpack_from("<I",h,20)[0]>=2;mapping=struct.unpack("<QQQ",read(s+32,24))
print('linkedit map',tuple(hex(x) for x in mapping))
assert mapping[0]==0x234508000 and mapping[2]==0x74000
for j in range(0x1d9):
 n,typ,sect,d,addr=struct.unpack('<IBBHQ',read(0x1254b0c0+j*16,16))
 assert n<0x361f374
 name=read(0x14b385e0+n,100).split(b'\0')[0]
 if name.startswith((b'_Apple80211Bind',b'_Apple80211Open')) or name in (b'_Apple80211Get',b'_Apple80211Set',b'_Apple80211CopyValue'):print(hex(addr),name)
