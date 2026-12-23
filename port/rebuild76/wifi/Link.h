#pragma once
#include "Outbound.h"
namespace t733 {
struct LinkIo {
    volatile uint8_t *smem;
    volatile uint32_t *mutex;
    volatile uint32_t *send;
};
enum class LinkResult : uint32_t {
    Published, InvalidMapping, LocalBusy, Busy, LockFailed, InvalidSmem, Layout, Active,
    Changed, RecordFailed, CommitFailed, VerifyFailed, OwnershipLost, ReleaseFailed
};
struct LinkReport { uint32_t low,high,planned,observed,notified; };
LinkResult publishWpss(LinkIo io, LinkReport &report);
struct Arc { uint32_t addr,level; };
struct Resources { Arc cx,mx,xo; };
enum class DbResult : uint32_t { Ok, Invalid, Table, Entry, Level, Missing };
DbResult arcResources(const volatile uint8_t *mem, uint32_t size, Resources &out);
}
