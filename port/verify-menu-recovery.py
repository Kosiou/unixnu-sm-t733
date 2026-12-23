"""Compile the board's actual recovery routine against a strict mock bus."""
from pathlib import Path
import subprocess
import tempfile

src = Path("core/package/UniXNUPkg/Library/UniXNULib/T733Recovery.c").read_text()
mock = r'''
#include <stdint.h>
#include <stddef.h>
#include <assert.h>
#include <stdio.h>
#include <wchar.h>
#define VOID void
#define CONST const
typedef wchar_t CHAR16;
typedef void (*T733_PROGRESS)(void *,const CHAR16 *);
#define MAX_UINTN SIZE_MAX
#define STATIC static
#define BIT27 (1u<<27)
#define TRUE 1
#define FALSE 0
#define TPL_NOTIFY 16
#define EFI_ERROR(x) ((x)!=0)
enum {EFI_SUCCESS,EFI_UNSUPPORTED,EFI_DEVICE_ERROR,EFI_ACCESS_DENIED,EFI_NOT_READY,EFI_TIMEOUT,EfiResetCold};
typedef int EFI_STATUS, EFI_TPL, BOOLEAN;
typedef uint8_t UINT8;
typedef uint32_t UINT32;
typedef size_t UINTN;
enum {OK,VERSION,MISSING,FOREIGN,DUPLICATE,CHANGING,LOST,DRIFT,FAULT,TIMEOUT};
static unsigned apid, mode, step, fault_at, value, staged, writes, resets, stalls, active;
static unsigned obs(void){return 0x0e600000+0x80*apid;}
static unsigned wr(void){return 0x0c600000+0x10000*apid;}
static UINT32 MmioRead32(UINTN a){
 assert(active);
 if(a==0xc440000) return mode==VERSION?0:0x50020000;
 if(a>=0xc440900 && a<0xc441100){
   unsigned i=(a-0xc440900)/4;
   return mode!=MISSING && (i==apid || (mode==DUPLICATE && i==1)) ? 0x7100 : 0;
 }
 if(a==0xc40a700+apid*4 || a==0xc40a704) return mode==FOREIGN ? 1 : 0;
 if(a==obs()+8 || a==wr()+8){
   assert(a==(step==3?wr():obs())+8);
   if(step==fault_at && mode==FAULT) return 5;
   if(step==fault_at && mode==TIMEOUT) return 0;
   return 1;
 }
 assert(a==obs()+0x18);
 return value ^ (step==2 && mode==CHANGING);
}
static void MmioWrite32(UINTN a, UINT32 x){
 assert(active);
 if(a==wr()+0x10){
   assert(step==2 && x==((value&1)|2)); staged=x; return;
 }
 ++step;
 if(a==wr()){
   assert(step==3 && x==0x480 && ++writes==1);
   if(mode!=LOST) value=staged;
 }else{
   assert(a==obs() && (step==1 || step==2 || step==4 || step==5) && x==(BIT27|0x480));
 }
}
static int raise_tpl(int x){assert(!active && x==16); active=1; return 4;}
static void restore_tpl(int x){assert(active && x==4); active=0;}
static int shows;
static void show(void *c,const CHAR16 *msg){
 assert(!c && !active && msg && *msg); ++shows;
}
static void stall(int n){
 if(n==1){assert(active); ++stalls; return;}
 assert(!active && (n==1000000 || n==2000000));
 if(mode==DRIFT && n==2000000) value^=2;
}
static void reset(int t,int s,int n,void *buf){
 assert(!active && step==5 && shows==3 && t==EfiResetCold && !s && !n && !buf); ++resets;
}
static struct {int (*RaiseTPL)(int); void (*RestoreTPL)(int); void (*Stall)(int);} bs={raise_tpl,restore_tpl,stall}, *gBS=&bs;
static struct {void (*ResetSystem)(int,int,int,void*);} rt={reset}, *gRT=&rt;
'''
tests = r'''
static void test(unsigned m, unsigned raw, unsigned f){
 BOOLEAN attempted=-1;
 mode=m; shows=step=writes=resets=stalls=staged=0; value=raw; fault_at=f;
 // The mock reset returns, which must also be treated as a failure.
 assert(T733RebootRecovery(&attempted,show,NULL)!=EFI_SUCCESS && !active);
 int valid=raw<2 || raw==40 || raw==41;
 assert(resets==(m==OK && valid));
 assert(writes==(unsigned)attempted);
 assert(writes==(unsigned)(valid && (m==OK || m==DRIFT || m==LOST || ((m==FAULT || m==TIMEOUT) && f>=3))));
 assert(value==(m==DRIFT ? (raw&1) : writes && m!=LOST ? ((raw&1)|2) : raw));
 assert(stalls==(m==TIMEOUT?1000:0));
}
int main(void){
 for(apid=0;apid<512;apid+=511){
   for(unsigned r=0;r<256;r++) test(OK,r,0);
   for(unsigned m=VERSION;m<=DRIFT;m++) test(m,1,0);
   for(unsigned f=1;f<=5;f++){test(FAULT,40,f);test(TIMEOUT,0,f);}
 }
 puts("PASS 546 PMIC cases including all initial bytes, APID bounds, owner, errors, timeouts and unexpected reset return");
}
'''
with tempfile.TemporaryDirectory() as tmp:
    c = Path(tmp)/"reason.c"
    c.write_text(mock + src[src.index("STATIC EFI_STATUS"):src.rindex("#endif")] + tests)
    subprocess.run(["cc","-std=c11","-Wall","-Werror",c,"-o",c.with_suffix("")],check=True)
    subprocess.run([c.with_suffix("")],check=True)
