#include "Power.h"
#include <cassert>
#include <cstring>
#include <vector>
#include <string>
using namespace t733;
namespace {
struct Fake {
    struct P {
        Fake *owner;
        Vote before{2,1,3},boost{8,6,3};
        bool qmp(bool on){return owner->step(on?'n':'f');}
        bool apply(Vote v){return owner->step(v.mx==8?'b':'r');}
    } power{this};
    std::string log;
    char fail;
    bool step(char c){ log+=c;return c!=fail; }
    bool valid(){return step('v');}
    bool init(){return step('i');}
    bool reserve(){return step('m');}
    bool copy(){return step('c');}
    bool start(){return step('a');}
    void observe(){step('o');}
    bool stop(){return step('s');}
};
void run(char fail,const char *expect,Phase phase) {
    Fake d{};
    d.fail=fail;
    auto result=exercise(d);
    assert(d.log==expect && result.phase==phase);
    if (!fail) assert(result.restored && result.stopped && result.off);
    if (fail=='s') assert(!result.stopped && !result.off && !result.restored);
}
uint32_t rsc[0x10000/4],aop[256],send;
constexpr unsigned t0=0xd00,t1=t0+672;
unsigned mode;
void advance(unsigned) {
    if (mode==1) aop[32]=0;
    if (mode==2) {
        rsc[0xd04/4]=2;
        for(unsigned i=0;i<3;++i) rsc[(t1+0x3c+20*i)/4]=0x10100;
    }
}
void hardware() {
    Resources resources={{0x30000,6},{0x30010,8},{0x300b0,3}};
    Power p{rsc,aop,&send,advance};
    assert(!p.inspect(resources));
    rsc[3]=(8u<<27)|(2u<<12);
    assert(!p.inspect(resources));
    rsc[(t0+0x34)/4]=0x30010;
    rsc[(t0+0x34+20)/4]=0x30000;
    rsc[(t0+0x34+140)/4]=0x300b0;
    rsc[(t0+0x38)/4]=9;
    rsc[(t0+0x38+20)/4]=1;
    rsc[(t0+0x38+140)/4]=3;
    rsc[(t1+0x1c)/4]=1;
    assert(!p.inspect(resources));
    rsc[(t1+0x1c)/4]=0;
    assert(p.inspect(resources) && p.slot==1 && p.boost.mx==9 && p.boost.cx==6);
    resources.mx.level=7;
    assert(!p.inspect(resources));
    resources.mx.level=8;
    assert(p.inspect(resources));
    send=42;
    assert(!p.qmp(true) && send==42);
    aop[0]=0x4d41494c; aop[1]=1;
    aop[5]=aop[10]=aop[12]=0xffff;
    aop[13]=128; aop[14]=928;
    assert(!p.qmp(true) && send==42);
    aop[14]=128;
    aop[32]=4;
    assert(!p.qmp(true) && send==42);
    aop[32]=0;
    assert(!p.qmp(true) && send==0 && aop[32]==96);
    assert(!strcmp((char*)&aop[33],"{class: image, res: load_state, name: wpss, val: on}"));
    mode=1; aop[32]=0;
    assert(p.qmp(false) && !strcmp((char*)&aop[33],"{class: image, res: load_state, name: wpss, val: off}"));
    auto *orig=rsc+t0/4;
    std::vector<uint32_t> saved(orig,orig+672/4);
    mode=2;
    assert(p.apply(p.boost));
    assert(rsc[(t1+0x38)/4]==9 && rsc[(t1+0x38+20)/4]==6 && !rsc[(t1+0x1c)/4]);
    rsc[0xd04/4]=0;
    assert(p.apply(p.before));
    assert(rsc[(t1+0x38+20)/4]==1);
    mode=0; rsc[0xd04/4]=0;
    assert(!p.apply(p.boost) && !p.apply(p.before));
    // DRV2 IRQ clear is shared across both slots at 0xd08. Only bit 1 is ours.
    assert(rsc[0xd08/4]==2);
    saved[2]=2;
    assert(!memcmp(orig,saved.data(),672));
}

// Replay the WPSS04 sequence with the real power code and memory-backed
// registers. No interrupt is delivered. Model a stuck pending IRQ separately.
struct NoPas {
    Power power;
    bool valid() {
        return power.inspect({{0x30000,6},{0x30010,8},{0x300b0,3}});
    }
    bool init(){assert(false);return false;}
    bool reserve(){assert(false);return false;}
    bool copy(){assert(false);return false;}
    bool start(){assert(false);return false;}
    void observe(){assert(false);}
    bool stop(){assert(false);return false;}
};
void replay04(bool stuckPending) {
    memset(rsc,0,sizeof(rsc));
    memset(aop,0,sizeof(aop));
    rsc[3]=(8u<<27)|(2u<<12);
    rsc[(t0+0x34)/4]=0x30010;
    rsc[(t0+0x34+20)/4]=0x30000;
    rsc[(t0+0x34+140)/4]=0x300b0;
    rsc[(t0+0x38)/4]=2;
    rsc[(t0+0x38+20)/4]=2;
    rsc[(t0+0x38+140)/4]=3;
    rsc[0xd04/4]=stuckPending?2:0;
    aop[0]=0x4d41494c; aop[1]=1;
    aop[5]=aop[10]=aop[12]=0xffff;
    aop[13]=728; aop[14]=128;
    mode=1;
    NoPas d{{rsc,aop,&send,advance}};
    auto c=exercise(d);
    assert(d.power.slot==1 && c.phase==Phase::Restore && !c.stopped && !c.restored && c.off);
    assert(!strcmp((char*)&aop[33],"{class: image, res: load_state, name: wpss, val: off}"));
    // Identical phase=9 can mean no command or a command without completion.
    assert(rsc[(t1+0x1c)/4]==(stuckPending?0u:7u));
    assert(rsc[(t1+0x38)/4]==(stuckPending?0u:8u));
    assert(rsc[(t1+0x38+20)/4]==(stuckPending?0u:6u));
}
}
int main() {
    run(0,"vnbimcaosrf",Phase::Done);
    run('v',"v",Phase::Preflight);
    run('n',"vn",Phase::Notify);
    run('b',"vnbrf",Phase::Boost);
    run('i',"vnbirf",Phase::Metadata);
    run('m',"vnbimsrf",Phase::Reserve);
    run('c',"vnbimcsrf",Phase::Copy);
    run('a',"vnbimcasrf",Phase::Start);
    run('s',"vnbimcaos",Phase::Stop);
    run('r',"vnbimcaosrf",Phase::Restore);
    run('f',"vnbimcaosrf",Phase::Off);
    hardware();
    replay04(false);
    replay04(true);
}
