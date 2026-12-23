import datetime,json,re,statistics,sys,bisect
from pathlib import Path
for name in sys.argv[1:]:
 f=Path(name)
 raw=f.read_bytes()
 freq=re.search(rb'CPU timing frequency=(\d+)',raw)
 if not freq:print(f.name,'waiting for CPU timing');continue
 hz=int(freq[1])
 offsets=[];times=[]
 for line in (f.parent/'events.jsonl').open():
  if f.name not in line:continue
  e=json.loads(line)
  if e['event']=='receive' and e['file']==f.name:
   offsets.append(e['offset']);times.append(datetime.datetime.fromisoformat(e['time']).timestamp())
 def at(pos):return times[bisect.bisect_right(offsets,pos)-1]
 vals=[]
 for m in re.finditer(rb'CPU frame=(\d+) .*?copy_ticks=(\d+) .*?bytes=(\d+)',raw):
  vals.append((at(m.start()),int(m[1]),int(m[2])*1000/hz))
 print(f.name,hz,len(vals),'samples')
 if vals:
  print('last',vals[-1][1],'copy_ms',round(vals[-1][2],2))
  setup=raw.find(b'name=Setup path=')
  if setup<0:continue
  start=at(setup)
  print('Setup after',round(start-times[0],2),'s')
  first=next((v[0] for v in vals if v[0]>=start),None)
  if first is not None:
   seg=[v for v in vals if 0<=v[0]-first<=26]
   dt=seg[-1][0]-first
   if dt>0:print("first 26s",seg[0][1],seg[-1][1],round(dt,2),round((seg[-1][1]-seg[0][1])/dt,2),"fps",round(statistics.median(v[2] for v in seg),2),"ms")
  for lo,hi in [(0,60),(10,55),(60,120)]:
   sample=[v for v in vals if lo<=v[0]-start<=hi]
   if len(sample)<2:continue
   t,n,_=sample[0];u,k,_=sample[-1]
   if u>t:print(lo,hi,n,k,round(u-t,2),'s',round((k-n)/(u-t),2),'fps',round(statistics.median(v[2] for v in sample),2),'ms median copy')
