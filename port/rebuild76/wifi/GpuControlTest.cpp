// Host mocks for the WPSS04 and WPSS05 IOKit request.
#include <cassert>
#include <cstdint>
#include <cstring>
namespace {
using IOReturn=uint32_t;
constexpr IOReturn kIOReturnSuccess=0,kIOReturnBusy=1,kIOReturnNotReady=2,denied=3;
enum class Mode { MissingMatch, MissingControl, UnknownState, AlreadyAttempted, NoMemory, BadDict, Busy, Denied, OK };
Mode mode;
unsigned requests,refs;
struct Object {
    void release() {assert(refs); --refs;}
};
Object yes,no;
auto *kOSBooleanTrue=&yes, *kOSBooleanFalse=&no;
template<class T> T *retain(T *p) {++refs; return p;}
#define OSSafeReleaseNULL(p) do { if(p) (p)->release(); (p)=nullptr; } while(0)
struct OSDictionary : Object {
    bool valid=false;
    static OSDictionary *withCapacity(unsigned n) {
        assert(n==1);
        static OSDictionary d;
        d.valid=false;
        return mode==Mode::NoMemory?nullptr:retain(&d);
    }
    bool setObject(const char *key,Object *val) {
        assert(!strcmp(key,"Start") && val==kOSBooleanTrue);
        valid=mode!=Mode::BadDict;
        return valid;
    }
};
struct IOService : Object {
    static Object *serviceMatching(const char *name) {
        assert(!strcmp(name,"NativeAdrenoControl"));
        static Object match;
        return mode==Mode::MissingMatch?nullptr:retain(&match);
    }
    static IOService *waitForMatchingService(Object *p,uint64_t ns) {
        assert(p && ns==15000000000ULL);
        static IOService instance;
        return mode==Mode::MissingControl?nullptr:retain(&instance);
    }
    Object *copyProperty(const char *name) {
        assert(!strcmp(name,"Attempted"));
        if (mode==Mode::UnknownState) return nullptr;
        return retain(mode==Mode::AlreadyAttempted?kOSBooleanTrue:kOSBooleanFalse);
    }
    IOReturn setProperties(OSDictionary *d) {
        assert(d && d->valid && !requests);
        ++requests;
        return mode==Mode::Denied?denied:mode==Mode::Busy?kIOReturnBusy:kIOReturnSuccess;
    }
};
volatile uint32_t native_adreno_a6xx_stats[24];
#ifndef WPSS_VERSION
#define WPSS_VERSION 4
#endif
#define printf(...) ((void)0)
#include "GpuControl.inc"
#undef printf
void test(Mode m, bool accepted, unsigned calls) {
    mode=m; requests=0;
    assert(requestGpu()==accepted && requests==calls && !refs);
    assert(!gpuReady());
}
}
int main() {
    test(Mode::MissingMatch,false,0);
    test(Mode::MissingControl,false,0);
    test(Mode::UnknownState,false,0);
    test(Mode::AlreadyAttempted,true,0);
    test(Mode::NoMemory,false,0);
    test(Mode::BadDict,false,0);
    test(Mode::Busy,true,1);
    test(Mode::Denied,false,1);
    test(Mode::OK,true,1);
    auto *s=native_adreno_a6xx_stats;
    for (unsigned i=0;i<=8;++i) for (unsigned z=0;z<=6;++z)
        for (unsigned err=0;err<4;++err) {
            s[0]=i; s[16]=z; s[17]=err&1; s[18]=err>>1;
            assert(gpuReady()==(i==7 && z==6 && !err));
        }
}
