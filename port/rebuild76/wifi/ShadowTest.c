// SPDX-License-Identifier: BSD-2-Clause-Patent
// Host only. Run Linux's patched configuration and binding against the exact
// shadow table sent in the QMI fixture. No MMIO, Linux device or USB needed.
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "AthRegisters.h"
#include <sys/hakios.lx.h>
#include "ce-fixture.h"
typedef uint32_t u32;
typedef uint8_t u8;
enum hal_ring_type { RING_TEST };
enum { ATH11K_HW_WCN6750_HW10 = 5, HAL_SRNG_DIR_SRC = 1, HAL_SRNG_DIR_DST = 2 };
struct hal_srng_config { u32 reg_start[2]; uint16_t reg_size[2]; int ring_dir; };
struct hal_srng {
    int ring_dir;
    u32 flags;
    uint64_t timestamp;
    union {
        struct { u32 hp,reap_hp,*tp_addr,cached_tp,*hp_addr,low_threshold,last_tp; } src_ring;
        struct { u32 tp; volatile u32 *hp_addr; u32 cached_hp,*tp_addr,loop_cnt;
                 uint16_t max_buffer_length; u32 last_hp; } dst_ring;
    } u;
};
struct ath11k_hal {
    struct hal_srng_config srng_config[1];
    int num_shadow_reg_configured;
    u32 shadow_reg_addr[36];
};
struct regs { u32 hal_shadow_base_addr,hal_seq_wcss_umac_ce0_src_reg; };
struct ath11k_base {
    struct ath11k_hal hal;
    int hw_rev;
    void *mem, *mem_ce;
    u32 mem_len;
    struct { int supports_shadow_regs; struct regs *regs; bool ce_remap; } hw_params;
};
static struct { unsigned how,refused,writes,said; bool mission,closed; } bus={.how=2};
static u32 simulated[0x200000/4];
static unsigned stores,notices;
static bool dma=true;
void *map_window(void){return simulated;}
bool t733_dma_ready(void){return dma;}
int lx_os_rproc_boot(void){return 0;}
unsigned lx_os_option(const char *name){assert(!strcmp(name,"wifi_ending"));return 0;}
static void iowrite32(u32 value,u8 *address){
    uintptr_t offset=(uintptr_t)address-(uintptr_t)simulated;
    assert(!(offset&3) && offset<sizeof(simulated));
    simulated[offset/4]=value;
    ++stores;
}
#define GENMASK(h,l) ((UINT32_MAX>>(31-(h)))&(UINT32_MAX<<(l)))
#define lx_tell(...) (++notices)
#define said_write(...) false
#define lockdep_assert_held(...) ((void)0)
#define jiffies 99
#define WRITE_ONCE(a,v) ((a)=(v))
#define mb() __atomic_thread_fence(__ATOMIC_SEQ_CST)
#define dma_mb() mb()
#define dma_wmb() mb()
#define ath11k_hif_write32 bus_write32
static unsigned early;
#define ath11k_hal_srng_update_hp_tp_addr(...) (++early)
#define ath11k_dbg(...) ((void)0)
#include "shadow-hal.h"
static const struct { u32 start; uint16_t stride; int num, dst; } inputs[] = {
#include "shadow-cases.h"
};
static struct hal_srng_config config(int i)
{
    return (struct hal_srng_config){
        .reg_start = {0, inputs[i].start}, .reg_size = {0, inputs[i].stride},
        .ring_dir = inputs[i].dst ? HAL_SRNG_DIR_DST : HAL_SRNG_DIR_SRC
    };
}
static void reject(struct ath11k_base *ab, const struct hal_srng_config *cfg, int num)
{
    struct hal_srng ring = {0};
    assert(t733_bind_shadow(ab, &ring, cfg, num) == -EINVAL);
    assert(!ring.u.src_ring.hp_addr && !ring.u.dst_ring.tp_addr);
}
static void exercise_writes(struct ath11k_base *ab){
    static const uint8_t mode[]={0,3,1,0x22,0,11,0,1,4,0,0,0,0,0,16,1,0,0};
    static const uint8_t ack[]={2,3,1,0x22,0,7,0,2,4,0,0,0,0,0};
    ab->mem=ab->mem_ce=NULL;
    assert(lx_t733_confirm_mission(ab)==-EIO);
    bus_write32(ab,0x504,1);
    assert(bus.refused==1 && !stores);
    assert(t733_regs_activate(0x61e00000,ab->mem_len,true,true,mode,sizeof mode,ack,sizeof ack));
    assert(!lx_t733_confirm_mission(ab) && ab->mem==simulated && ab->mem_ce==simulated);
    assert(lx_t733_confirm_mission(ab)==-EINVAL);
    // Reproduce the old pre-mapping pointer arithmetic using a synthetic
    // BAR address. The resulting offset cannot hit any WCN6750 window.
    struct ath11k_base old=*ab;
    old.mem=(void *)(uintptr_t)0xffffff8012000000ULL;
    u32 hw=17;
    struct hal_srng stale={.ring_dir=HAL_SRNG_DIR_SRC,
        .u.src_ring={.hp=7,.tp_addr=&hw,.hp_addr=(u32 *)(uintptr_t)0x504}};
    for(unsigned i=0;i<12;++i)ath11k_hal_srng_access_end(&old,&stale);
    assert(bus.refused==13 && notices==8 && !bus.writes && !stores);
    bus.refused=notices=0;
    for(unsigned i=0;i<30;++i){
        const struct hal_srng_config cfg=config(i);
        struct hal_srng ring={.ring_dir=cfg.ring_dir};
        u32 value=0x100+i;
        assert(!t733_bind_shadow(ab,&ring,&cfg,inputs[i].num));
        u32 target=ab->hal.shadow_reg_addr[i];
        assert(!refused(ab,target));
        u32 physical=window(ab,target);
        assert(physical>=0x80000 && physical<0x180000 && !(physical&3));
        assert((physical>=0x100000)==(i>=20));
        if(inputs[i].dst){
            ring.u.dst_ring.hp_addr=&hw;
            ring.u.dst_ring.tp=value;
            ath11k_hal_srng_access_end(ab,&ring);
            assert(ring.u.dst_ring.last_hp==hw);
        }else{
            ring.u.src_ring.tp_addr=&hw;
            ring.u.src_ring.hp=value;
            ath11k_hal_srng_shadow_update_hp_tp(ab,&ring);
            assert(ring.u.src_ring.last_tp==hw);
            hw=value;
            ath11k_hal_srng_shadow_update_hp_tp(ab,&ring);
            hw=17;
        }
        assert(ring.timestamp==99 && stores==i+1 && bus.writes==i+1 && !bus.refused);
        assert(simulated[0x504/4+i]==value && !simulated[physical/4]);
    }
    // LMAC updates use memory shared with firmware. No register write.
    u32 shared=0;
    struct hal_srng lmac={.ring_dir=HAL_SRNG_DIR_SRC,.flags=HAL_SRNG_FLAGS_LMAC_RING,
        .u.src_ring={.hp=71,.tp_addr=&hw,.hp_addr=&shared}};
    ath11k_hal_srng_access_end(ab,&lmac);
    assert(shared==71 && lmac.u.src_ring.last_tp==hw);
    lmac=(struct hal_srng){.ring_dir=HAL_SRNG_DIR_DST,.flags=HAL_SRNG_FLAGS_LMAC_RING,
        .u.dst_ring={.tp=43,.hp_addr=&hw,.tp_addr=&shared}};
    ath11k_hal_srng_access_end(ab,&lmac);
    assert(shared==43 && lmac.u.dst_ring.last_hp==hw && bus.writes==30);
    bus.closed=true;
    bus_write32(ab,0x504,1);
    bus.closed=false;
    dma=false;
    bus_write32(ab,0x504,2);
    dma=true;
    assert(t733_regs_revoke());
    bus_write32(ab,0x504,3);
    assert(stores==30 && simulated[0x504/4]==0x100 && bus.refused==1);
    puts("PASS stale offset rejected, 30 HAL writes through Scion and T733 gates, LMAC shared pointers and revocation");
}
int main(void)
{
    static u32 bar[2][0x200000/4];
    struct regs regs = {0x504,0x01b80000};
    struct ath11k_base ab = { .hw_rev = ATH11K_HW_WCN6750_HW10,
        .mem_len = sizeof(bar[0]), .hw_params = {1, &regs, false} };
    _Static_assert(sizeof(inputs)/sizeof(*inputs) == 30, "WCN6750 table length");
    for (int i=0; i<30; ++i) {
        ab.hal.srng_config[0] = config(i);
        assert(!ath11k_hal_srng_update_shadow_config(&ab, RING_TEST, inputs[i].num));
    }
    assert(!early && ab.hal.num_shadow_reg_configured == 30);
    const unsigned char *table = linux_cfg + sizeof(linux_cfg) - 30*sizeof(u32);
    assert(table[-1] == 30 && table[-4] == 20);
    assert(!memcmp(table, ab.hal.shadow_reg_addr, 30*sizeof(u32)));
    for (int i=0; i<30; ++i) {
        struct hal_srng_config cfg = config(i);
        struct hal_srng ring = {0};
        int n = inputs[i].num;
        ab.mem_ce = ab.mem = NULL;
        reject(&ab, &cfg, n);
        for (int which=0; which<2; ++which) {
            ab.mem_ce = ab.mem = bar[which];
            assert(!t733_bind_shadow(&ab, &ring, &cfg, n));
            u32 *expect = bar[which]+0x504/4+i;
            if(inputs[i].dst)assert(ring.u.dst_ring.tp_addr==expect);
            else assert(ring.u.src_ring.hp_addr==expect);
        }
        struct ath11k_base bad = ab;
        bad.mem_ce = bar[0];
        reject(&bad, &cfg, n);
        bad = ab; bad.mem_len -= 4;
        reject(&bad, &cfg, n);
        bad = ab; bad.hw_params.supports_shadow_regs = 0;
        reject(&bad, &cfg, n);
        bad = ab; bad.hal.num_shadow_reg_configured = 29;
        reject(&bad, &cfg, n);
        bad = ab; bad.hal.shadow_reg_addr[i] = 0;
        reject(&bad, &cfg, n);
        bad = ab; bad.hal.shadow_reg_addr[(i+1)%30] = ab.hal.shadow_reg_addr[i];
        reject(&bad, &cfg, n);
        regs.hal_shadow_base_addr = 0x500;
        reject(&ab, &cfg, n);
        regs.hal_shadow_base_addr = 0x504;
        cfg.ring_dir = -1;
        reject(&ab, &cfg, n);
    }
    exercise_writes(&ab);
    ab.hw_rev = 0;
    assert(!ath11k_hal_srng_update_shadow_config(&ab, RING_TEST, inputs[29].num));
    assert(early == 1);
    puts("PASS 30 WCN6750 HP/TP bindings, deferred setup, BAR relocation, invalid and duplicate mappings");
}
