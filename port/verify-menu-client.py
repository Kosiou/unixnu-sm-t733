"""Offline checks. No real serial device or block device is opened."""
from pathlib import Path
import tempfile,subprocess,pty,os,threading,runpy
if not __debug__: raise SystemExit('assertions required')
client=runpy.run_path('t733-menu.py')
with tempfile.TemporaryDirectory() as d:
 t=Path(d)
 source=Path("core/package/UniXNUPkg/Library/UniXNULib/T733UsbMenu.c").read_text()
 def code(start,end):return source[source.index(start):source.index(end,source.index(start))]
 c=r'''
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <assert.h>
#include <stddef.h>
#define CONST const
#define STATIC static
#define AsciiStrCmp strcmp
#define StrCmp wcscmp
#define StrStr wcsstr
#include <wchar.h>
#define MAX_UINTN SIZE_MAX
#define TRUE 1
#define FALSE 0
#include <stdlib.h>
#define UniXNUEntryXnu 3
#define UniXNUEntryAction 2
#define ZeroMem(p,n) memset(p,0,n)
#define ReallocatePool(a,b,p) realloc(p,b)
static int dummy;
typedef char CHAR8;
typedef wchar_t CHAR16;
typedef uint8_t UINT8;
typedef size_t UINTN;
typedef size_t EFI_STATUS;
typedef int BOOLEAN;
#define VOID void
typedef struct {int Type,ConfirmCount;char *Id;wchar_t *Path,*Args,*Confirm,*Title;} UNIXNU_ENTRY;
typedef struct {size_t EntryCount;UNIXNU_ENTRY *Entries; void *Volume; int Timeout; size_t DefaultIndex;} UNIXNU_CONFIG;
static UNIXNU_ENTRY *mRecovery;
static struct {int Armed,BadLine; size_t Used,Stock,Test,Recovery,Pending;char Command[32];} Port;
''' + code('STATIC UINTN\nFindEntry','STATIC VOID\nResetStream') + code('STATIC CHAR8 mLast','STATIC VOID\nBulkDone')+r'''
#define SEND(x) Parse((UINT8 *)(x),sizeof(x)-1)
#define CHECK(x,y) assert(!strcmp(SEND(x),y))
int main(void) {
 UNIXNU_ENTRY entries[2]={{3,0,"xnu",L"p",L"normal",NULL},{3,0,"install",L"p",L"unsafe",NULL}};
 UNIXNU_CONFIG cfg={2,entries};
 assert(FindEntry(&cfg,"xnu",L"p")==0);
 assert(FindEntry(&cfg,"xnu",L"wrong")==MAX_UINTN);
 entries[0].Args=L"sheng-data-reset=2";assert(FindEntry(&cfg,"xnu",L"p")==MAX_UINTN);
 entries[0].Args=L"normal";entries[0].Confirm=L"erase";assert(FindEntry(&cfg,"xnu",L"p")==MAX_UINTN);
 entries[0].Confirm=NULL;entries[1]=entries[0];assert(FindEntry(&cfg,"xnu",L"p")==MAX_UINTN);
 cfg.Entries=malloc(sizeof(entries));memcpy(cfg.Entries,entries,sizeof(entries));
 cfg.Entries[1].Id="install";
 cfg.Entries[0].Path=L"\\EFI\\UniXNU\\Payloads\\kernel.macho";
 assert(!T733AppendRecovery(&cfg));
 cfg.Volume=&dummy;assert(!T733AppendRecovery(&cfg));
 cfg.Timeout=-1;cfg.DefaultIndex=1;assert(!T733AppendRecovery(&cfg));
 cfg.DefaultIndex=0;assert(T733AppendRecovery(&cfg)==&cfg.Entries[2]);
 assert(cfg.EntryCount==3 && !strcmp(cfg.Entries[1].Id,"install") && cfg.DefaultIndex==0);
 assert(mRecovery->Type==2 && !wcscmp(mRecovery->Title,L"Reboot to TWRP"));
 free(cfg.Entries);
 Port.Test=1;Port.Recovery=MAX_UINTN;
 CHECK("T733 LAST\n","T733 LAST FRESH\n");
 T733BootStage(5);T733BootReturned(0x800000000000000EULL);
 CHECK("T733 STATUS\n","T733 MENU 1 STOCK TEST\n");
 CHECK("T733 LAST\n","T733 LAST RETURNED 5 800000000000000E\n");
 assert(!Port.Armed && Port.Pending==MAX_UINTN);
 CHECK("T733 BOOT TEST\n","T733 REJECT\n");
 T733BootStage(1);T733BootReturned(0);
 assert(!SEND("T733 LA"));CHECK("ST\n","T733 LAST RETURNED 1 0000000000000000\n");
 CHECK("T733 LAST 0\n","T733 REJECT\n");
 CHECK("T733 BOOT STOCK\n","T733 REJECT\n");
 assert(!SEND("T733 ST"));CHECK("ATUS\n","T733 MENU 1 STOCK TEST\n");
 CHECK("T733 BOOT STOCK\n","T733 OK STOCK\n");assert(Port.Pending==0);
 CHECK("T733 BOOT TEST\n","T733 REJECT\n");assert(Port.Pending==MAX_UINTN);
 CHECK("T733 STATUS\n","T733 MENU 1 STOCK TEST\n");
 CHECK("T733 BOOT TEST\n","T733 OK TEST\n");assert(Port.Pending==1);
 Port.Test=MAX_UINTN;
 CHECK("T733 STATUS\n","T733 MENU 1 STOCK\n");CHECK("T733 BOOT TEST\n","T733 REJECT\n");
 CHECK("T733 STATUS\n","T733 MENU 1 STOCK\n");CHECK("T733 BOOT INSTALL\n","T733 REJECT\n");
 CHECK("T733 STATUS\n","T733 MENU 1 STOCK\n");CHECK("T733 BOOT STOCK\0x\n","T733 REJECT\n");
 CHECK("T733 STATUS\n","T733 MENU 1 STOCK\n");CHECK("T733 BOOT STOCK\nT733 BOOT STOCK\n","T733 REJECT\n");
 CHECK("T733 STATUS\n","T733 MENU 1 STOCK\n");CHECK("123456789012345678901234567890123T733 BOOT STOCK\n","T733 REJECT\n");
 assert(Port.Pending==MAX_UINTN);
 CHECK("T733 STATUS\n","T733 MENU 1 STOCK\n");CHECK("T733 BOOT TWRP\n","T733 REJECT\n");
 Port.Recovery=2;
 CHECK("T733 BOOT TWRP\n","T733 REJECT\n");
 CHECK("T733 STATUS\n","T733 MENU 2 STOCK TWRP\n");
 CHECK("T733 BOOT TWRP 1\n","T733 REJECT\n");
 Port.Test=1;
 CHECK("T733 STATUS\n","T733 MENU 2 STOCK TEST TWRP\n");
 assert(!SEND("T733 BOOT TW"));CHECK("RP\n","T733 OK TWRP\n");assert(Port.Pending==2);
 CHECK("T733 BOOT TWRP\n","T733 REJECT\n");
 CHECK("T733 STATUS\n","T733 MENU 2 STOCK TEST TWRP\n");
 CHECK("T733 BOOT TWRP\nT733 BOOT STOCK\n","T733 REJECT\n");
 assert(Port.Pending==MAX_UINTN);
 assert(!T733TakeDiagnostic());
 mRemoteXnu=TRUE;
 T733BootStage(4);
 assert(!T733TakeDiagnostic());
 mRemoteXnu=TRUE;
 T733BootReturned(3);
 assert(T733TakeDiagnostic());
 CHECK("T733 LAST\n","T733 LAST RETURNED 4 0000000000000003\n");
 CHECK("T733 STATUS\n","T733 REJECT\n");
 assert(!Port.Armed);
 Port.Armed=TRUE;
 CHECK("T733 BOOT TEST\n","T733 REJECT\n");
 Port.Armed=TRUE;
 CHECK("T733 BOOT STOCK\n","T733 REJECT\n");
 Port.Armed=TRUE;
 CHECK("T733 BOOT TWRP\n","T733 REJECT\n");
 assert(!Port.Armed && Port.Pending==MAX_UINTN);
 assert(!T733TakeDiagnostic());
 puts("PASS C menu selection and protocol, post-return diagnostic read only");
}
'''
 (t/'protocol.c').write_text(c)
 subprocess.run(['cc','-Wall','-Werror',t/'protocol.c','-o',t/'protocol'],check=True)
 subprocess.run([t/'protocol'],check=True)
for mode,reply,ok in [('twrp',b'T733 MENU 1 STOCK TEST\n',False),('twrp',b'T733 MENU 2 STOCK TEST TWRP\n',True),('twrp',b'T733 MENU 2 STOCK TWRP\n',True),('test',b'T733 MENU 2 STOCK TEST TWRP\n',True),('stock',b'T733 MENU 2 STOCK TWRP\n',True),(None,b'T733 MENU 1 STOCK\n',True),('stock',b'T733 MENU 1 STOCK\n',True),('test',b'T733 MENU 1 STOCK TEST\n',True),('test',b'T733 MENU 1 STOCK\n',False),('stock',b'T733 DEBUG\n',False)]:
 master,slave=pty.openpty()
 seen=[]
 def emulator():
  seen.append(os.read(master,128))
  os.write(master,reply)
  if ok and mode:
   seen.append(os.read(master,128))
   os.write(master,b'T733 OK '+mode.upper().encode()+b'\n')
 thread=threading.Thread(target=emulator,daemon=True)
 thread.start()
 try: client['exchange'](slave,mode)
 except RuntimeError: assert not ok
 else: assert ok
 thread.join(2)
 assert seen==[b'T733 STATUS\n']+([b'T733 BOOT '+mode.upper().encode()+b'\n'] if ok and mode else [])
 os.close(master);os.close(slave)
print('PASS host PTY')

# Model sysfs reusing the same USB topology path after a board restart.
import contextlib, io
with tempfile.TemporaryDirectory() as d, contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()):
 usb=Path(d)
 for name,value in [('idVendor','1209'),('idProduct','0001'),('serial','T733UEFI001'),('devnum','28')]:
  (usb/name).write_text(value)
 assert client['observe_boot'](usb,'27',1)==4
 assert client['observe_boot'](usb,'28',1)==3
 (usb/'serial').write_text('T733DBG001')
 assert client['observe_boot'](usb,'28',1)==3
 assert client['observe_boot'](usb,'27',1)==0
 try: client['observe_boot'](usb,'27',1,True)
 except RuntimeError: pass
 else: raise AssertionError
 (usb/'serial').write_text('T733UEFI001')
 assert client['observe_boot'](usb,'27',1,True)==4
 (usb/'idVendor').write_text('18d1')
 (usb/'idProduct').write_text('d001')
 client['observe_boot'].__globals__['verify_recovery']=lambda dev,num: 77 if dev==usb and num=='28' else -1
 assert client['observe_boot'](usb,'28',1,True)==3
 assert client['observe_boot'](usb,'27',1,True)==77
 (usb/'idVendor').write_text('0000')
 assert client['observe_boot'](usb,'27',1)==3
print('PASS menu re-enumeration, unchanged device, kernel USB and unrelated device')

for reply,ok in [(b'T733 LAST FRESH\n',True),(b'T733 LAST RETURNED 5 800000000000000E\n',True),
                 (b'T733 LAST RETURNED 6 800000000000000E\n',False),(b'T733 REJECT\n',False),
                 (b'T733 LAST RETURNED 1 00000\n',False),(b'T733 LAST FRESH\nT733 OK TEST\n',False)]:
 master,slave=pty.openpty()
 seen=[]
 def last():
  seen.append(os.read(master,128))
  os.write(master,reply)
 thread=threading.Thread(target=last,daemon=True)
 thread.start()
 try:client['exchange'](slave,None,last=True)
 except RuntimeError:assert not ok
 else:assert ok
 thread.join(2)
 assert seen==[b'T733 LAST\n']
 os.close(master);os.close(slave)
print('PASS LAST never sends STATUS or BOOT, invalid and legacy replies rejected')

# The host must leave the last tty reference open until the device leaves.
# Fail if close happens on receipt of OK. Retain no second slave reference.
import sys, select, time
from unittest.mock import patch
with tempfile.TemporaryDirectory() as folder:
 usb=Path(folder)
 (usb/'devnum').write_text('42')
 master,slave=pty.openpty()
 path=Path(os.ttyname(slave))
 original=client['main'].__globals__
 events=[]
 def peer():
  assert os.read(master,128)==b'T733 STATUS\n'
  os.close(slave)
  os.write(master,b'T733 MENU 2 STOCK TEST TWRP\n')
  assert os.read(master,128)==b'T733 BOOT TWRP\n'
  os.write(master,b'T733 OK TWRP\n')
  watcher=select.poll()
  watcher.register(master,select.POLLIN | select.POLLHUP)
  events.append(watcher.poll(250))
  os.close(master)
 t=threading.Thread(target=peer,daemon=True)
 with patch.dict(original,find_port=lambda:(path,usb),observe_boot=lambda *a,**k:0),patch.object(sys,'argv',['t733-menu.py','--boot','twrp']):
  t.start()
  begin=time.monotonic()
  assert client['main']()==0
  t.join(2)
  assert events==[[]] and .2<time.monotonic()-begin<4
print('PASS BOOT acknowledgement keeps tty open until device hangup without extra messages')
