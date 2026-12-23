"""Compile the actual Wi-Fi USB worker against a deterministic clock. No serial I/O."""
from pathlib import Path
import runpy, tempfile, subprocess as sp
from unittest.mock import patch
if not __debug__: raise SystemExit('requires assertions')
here=Path(__file__).resolve().parent
s=(here.parent/'usb-return02/Return.h').read_text()
worker=s[s.index('static void return_worker'):s.index('static void return_command')]
body=r'''
#include "AthReturn.h"
#include <stdio.h>
#include <stdint.h>
#include <assert.h>
#include <string.h>
#define T733_WIFI_RETURN 1
#define __unused __attribute__((unused))
#define NSEC_PER_SEC 1000
#define NSEC_PER_MSEC 1
#define THREAD_UNINT 0
#define THREAD_CONTINUE_NULL 0
#define RB_AUTOBOOT 0
#define os_atomic_store(p,v,o) (*(p)=(v))
#define mach_absolute_time() now
#define get_system_inshutdown() shutdown_now
#define clock_interval_to_deadline(n,u,t) (*(t)=now+(n)*(u))
#define assert_wait_deadline(p,flag,t) (assert((p)==&return_pending),wake=(t))
typedef int wait_result_t;
static int return_pending, return_armed, panicking, shutdown_now, reads, boots;
static uint64_t now,wake;
static const char *scenario;
#define test(s) (!strcmp(scenario,(s)))
static bool return_idle(uint8_t prior){return prior==0;}
static int native_qcom_spmi_read(int a,int b,uint8_t *out,int n){
    assert(!a && b==0x7148 && n==1);
    reads++;
    *out=(test("reason") && reads>1)?2:0;
    return test("pre") || (test("post") && reads>1);
}
static int reboot_kernel(int op,void *arg){
    assert(!op && !arg && return_armed && t733_radio_request()==T733_RADIO_SAFE);
    ++boots;return -1;
}
static void thread_block(int ignored){
    (void)ignored;
    assert(!return_armed);
    now=wake;
    if(now==50){
        assert(t733_radio_requested());
        if(test("panic"))panicking=1;
        if(test("shutdown"))shutdown_now=1;
    }
    if(now==100 && !test("timeout") && !test("late"))t733_radio_finish(!test("fault"));
    if(now==180000 && test("late"))t733_radio_finish(true);
    if(now==850 && test("during"))shutdown_now=1;
}
''' + worker + r'''
int main(int argc,char **argv){
    assert(argc==2);
    scenario=argv[1];
    if(!test("early"))assert(t733_radio_claim());
    if(test("already"))t733_radio_finish(true);
    if(test("failed"))t733_radio_finish(false);
    return_worker(NULL,0);
    assert(!return_armed && !t733_radio_claim());
    assert(boots==(test("early") || test("ok") || test("already")));
    if(test("timeout") || test("late"))assert(now==180000 && reads==1);
    if(test("fault") || test("failed")){
        t733_radio_finish(true);
        assert(t733_radio_request()==T733_RADIO_FAULT);
    }
    if(test("pre"))assert(!t733_radio_requested());
}
'''
with tempfile.TemporaryDirectory() as tmp:
    c=Path(tmp)/'worker.c'
    c.write_text(body)
    exe=c.with_suffix('')
    sp.run(['clang','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
        '-fno-sanitize-recover=all','-I',here,here/'AthReturn.c',c,'-o',exe],check=True)
    for case in 'ok early already pre post reason fault failed timeout late panic shutdown during'.split():
        p=sp.run([exe,case],check=True,stdout=sp.PIPE)
        assert (b'RETURN accepted' in p.stdout)==(case in ('ok','early','already','during'))
print('PASS USB return worker, early cancellation, drain, fault, timeout, late completion and PMIC recheck')
query=runpy.run_path(str(here.parents[1]/'t733-return.py'))['query']
class Port:
    in_waiting=128
    def __init__(self,chunks):
        self.chunks=iter(chunks)
        self.now=0
        self.sent=[]
    def write(self,msg):
        self.sent.append(msg)
        return len(msg)
    def read(self,n):
        delay,data=next(self.chunks)
        self.now+=delay
        return data
for outcome in ['ok','fault','timeout','repeat']:
    chunks=[(1,b'T733 RETURN draining wi'),(1,b'fi\r\n')]
    if outcome=='ok':chunks.extend([(170,b''),(1,b'T733 RETURN accepted\n')])
    if outcome=='fault':chunks.append((20,b'T733 RETURN stopped wifi\n'))
    if outcome=='timeout':chunks.append((186,b''))
    if outcome=='repeat':chunks.extend([(170,b'T733 RETURN draining wifi\n'),(16,b'')])
    port=Port(chunks)
    with patch('time.monotonic',side_effect=lambda:port.now),patch('builtins.print'):
        try:query(port,b'return recovery test',rb'T733 RETURN accepted')
        except TimeoutError:assert outcome in ('repeat','timeout')
        except RuntimeError:assert outcome=='fault'
        else:assert outcome=='ok'
    assert port.sent==[b'return recovery test\n']
print('PASS host single write, split drain message, bounded extension, refusal and lost ACK')
from io import BytesIO
records = (b'T733 RETURN PMK8350 read=0 reason=0\nT733 RETURN draining wifi\n'
           b'T733 WLAN PAS begin=6\nT733 WLAN SCM op=6 resumes=1 busy_retries=0 pending=0\n'
           b'T733 WLAN PAS op=6 transport=0 rc=0\nT733 WLAN pas_init=1 started=1 safe=1 runner=0\n'
           b'T733 WLAN drain=1 pas=1 rails=1 off=1 detach=1 clean=1\n'
           b'T733 WLAN return_ready=1\nT733 WLAN worker result=0\nT733 RETURN accepted\n')
noise = (b'T733 RETURN v1 fake-challenge\nreturn recovery fake-response\n'
         b'T733 WLAN drain=1 unexpected\nT733 WLAN worker result=5 private\n')
wire = noise + records.replace(b'\n', b'\r\n')
for size in (1,2,7,31,128,len(wire)):
    port=Port((0,wire[i:i+size]) for i in range(0,len(wire),size))
    log=BytesIO()
    with patch('time.monotonic',side_effect=lambda:port.now),patch('builtins.print'):
        query(port,b'return recovery test',rb'T733 RETURN accepted',drain_log=log)
    assert log.getvalue()==records and len(port.sent)==1
after=b'vfs_unmountall(nonsystem) start\r\ndisk1s1 unmounting volume Da'
for n in range(1,len(b'T733 RETURN accepted\r\n')+1):
    port=Port([(0,wire[:-n]),(1,wire[-n:]+after)])
    log=BytesIO()
    with patch('time.monotonic',side_effect=lambda:port.now),patch('builtins.print'):
        query(port,b'return recovery test',rb'T733 RETURN accepted',drain_log=log)
    assert log.getvalue()==records+after and len(port.sent)==1
print('PASS coalesced acknowledgement and initial shutdown bytes, authenticated exchange excluded')
for marker in (b'T733 PANIC', b'initproc exited', b'panic(cpu'):
    for n in range(len(marker)):
        port=Port([(0,marker[:n]),(1,marker[n:]+b'\nT733 RETURN accepted\n')])
        log=BytesIO()
        try:query(port,b'return recovery test',rb'T733 RETURN accepted',drain_log=log)
        except RuntimeError:pass
        else:raise AssertionError('Panic accepted')
        assert b'T733 PANIC' in log.getvalue() and len(port.sent)==1
print('PASS segmented Wi-Fi stop capture, no challenge or echo, panic takes precedence over ACK')
desktop=query.__globals__['truncated_desktop']
names=[b'backboardd',b'configd',b'runningboardd',b'wifid']+[b'other']*252
boot=b'NativeProcess: exec-success pid=27 name=SpringBoard path=test\n'
boot+=b''.join(b'NativeProcess: exec-success pid=%d name=%s path=test\n'%(100+i,name)
               for i,name in enumerate(names[:4]))
page=b'T733 TASKS: begin processes=256 examined=256 exec_or_dead_skipped=0 truncated=1 time_limit=0; test\n'
page+=b''.join(b'T733 PROC: pid=%d name=%s pstat=2 threads=3 focus=0 task_busy=0 name_busy=0 truncated=0\n'
               %(100+i,name) for i,name in enumerate(names))
page+=b'T733 FOCUS: name=SpringBoard observed=0\n'
port=Port((0,page[i:i+127]) for i in range(0,len(page),127))
answer=query(port,b'tasks SpringBoard',rb'T733 FOCUS: name=SpringBoard observed=([01])')
assert answer[1]==b'0' and desktop(answer.string,boot) and len(port.sent)==1
for old,new in [(b'truncated=1',b'truncated=0'),(b'time_limit=0',b'time_limit=1'),
                (b'pid=105 ',b'pid=27 '),(b'pid=101 ',b'pid=102 '),(b'wifid',b'other'),
                (b'pid=100 ',b'pid=22 '),(b'threads=3',b'threads=0'),(b'pstat=2',b'pstat=4'),
                (b'name_busy=0',b'name_busy=1'),(b'observed=0',b'observed=1')]:
    assert not desktop(page.replace(old,new,1),boot)
for suffix in (b'panic(cpu',b'T733 PANIC',b'initproc exited',
               b'NativeProcess: exit pid=27 name=SpringBoard status=9\n',boot):
    assert not desktop(page,boot+suffix)
assert not desktop(page+page,boot) and not desktop(page,b'')
print('PASS truncated task page requires matching boot and four live services, rejects exit and partial records')
