import sys,subprocess as sp,struct,re
from pathlib import Path
b=Path('IO80211.text').read_bytes()
base=0x1dfd7e000
s,e=[int(x,16) for x in sys.argv[1:]]
words=b[s-base:e-base]
lines=sp.check_output(['llvm-mc','--triple=aarch64-apple-ios','--disassemble'],input=' '.join('0x%02x'%x for x in words),text=True)
asm=[line for line in lines.strip().splitlines() if not line.strip().startswith(".")]
assert len(asm)==len(words)//4,(len(asm),len(words)//4)
for i,ln in enumerate(asm):
 a=s+i*4
 m=re.search(r'\b(b(?:l|\.\w+)?|t?cbn?z|tbn?z|adrp?)\s+.*?#(-?\d+)',ln)
 if m:ln+=' ; '+hex(((a&~4095) if m[1]=='adrp' else a)+int(m[2]))
 print(hex(a),ln)
