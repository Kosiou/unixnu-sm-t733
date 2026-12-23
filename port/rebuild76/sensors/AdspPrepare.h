// SPDX-License-Identifier: BSD-2-Clause-Patent
// Private board integration. The AP buffer is separate from WPSS and the
// firmware reservation. Preparation never changes a mailbox or calls PAS.
#pragma once
#include "AdspImage.h"
#include "AdspSmem.h"

namespace t733::sensors::image {
struct Metadata {
    static constexpr unsigned capacity = 3 * 4096;
    IOBufferMemoryDescriptor *object = nullptr;
    uint64_t physical = 0;
    bool prepared = false;
    static_assert(metadata > 8192 && metadata <= capacity);

    unsigned create()
    {
        if (object || physical || prepared) return 1;
        IOOptionBits flags = IOOptionBits(kIODirectionInOut) | IOOptionBits(kIOMemoryMapperNone);
        flags |= kIOMapWriteCombineCache;
        flags |= kIOMemoryPhysicallyContiguous;
        object = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(kernel_task, flags, capacity, 0xfffffff000ULL);
        if (!object || object->getLength() != capacity) return 2;
        if (object->prepare() != kIOReturnSuccess) return 3;
        prepared = true;
        auto *ptr = static_cast<uint8_t *>(object->getBytesNoCopy());
        if (!ptr || (reinterpret_cast<uintptr_t>(ptr) & 4095)) return 4;
        uint64_t first = 0;
        for (unsigned off = 0; off < capacity; off += 4096) {
            IOByteCount length = 0;
            const uint64_t pa = object->getPhysicalSegment(off, &length, kIOMemoryMapperNone);
            if (!off) first = pa;
            if (!pa || (pa & 4095) || length < 4096 || first > (1ULL << 40) - capacity ||
                pa != first + off || (pa >= base && pa < base + span)) return 5;
        }
        memcpy(ptr, t733_adsp_stock, metadata);
        memset(ptr + metadata, 0, capacity - metadata);
        __asm__ volatile("dsb sy" ::: "memory");
        const volatile uint8_t *check = ptr;
        for (unsigned i = 0; i < capacity; ++i)
            if (check[i] != (i < metadata ? t733_adsp_stock[i] : 0)) return 6;
        physical = first;
        return 0;
    }

    bool close()
    {
        if (prepared && object->complete() != kIOReturnSuccess) return false;
        if (object) object->release();
        *this = {};
        return true;
    }
};

inline bool mailboxIdle(const volatile uint32_t *m)
{
    if (!m || m[0] != 0x4d41494c || m[1] != 1 ||
        m[5] != 0xffff || m[10] != 0xffff || m[12] != 0xffff) return false;
    const uint32_t size = m[13], offset = m[14];
    if (offset < 64 || offset % 4 || offset > 1024 || size < 100 || size > 1024 - offset)
        return false;
    __asm__ volatile("dmb oshld" ::: "memory");
    return !m[offset / 4] && m[13] == size && m[14] == offset;
}

struct Preparation {
    Image layout {};
    Metadata mdt {};
    OutboundPlan plan {};

    bool inspect(const volatile uint8_t *smem, const volatile uint32_t *aop)
    {
        unsigned option = 0;
        if (!PE_parse_boot_argn("t733-adsp-info", &option, sizeof(option)) || option < 3 || option > 16 ||
            !t733_radio_owned() || t733_radio_requested() || get_system_inshutdown()) return false;
        const auto rc = t733_adsp_layout(&layout);
        const bool freeBank = !pmap_has_managed_page(atop_64(base), atop_64(base + span - 1));
        const bool link = planAdsp(smem, 2u << 20, plan);
        const bool qmp = mailboxIdle(aop);
        const unsigned result = !rc && freeBank && link && qmp ? mdt.create() : 7;
        const bool closed = mdt.close();
        printf("T733 ADSP image rc=%u files=%u subpage=%u holes=%u free=%u edge=%u gap=%u qmp=%u buffer=%u closed=%u\n",
               rc, layout.parts, layout.subpage, layout.holes, unsigned(freeBank), unsigned(link),
               plan.high - plan.low, unsigned(qmp), result, unsigned(closed));
        return option >= 4 && !result && closed;
    }
};
} // namespace t733::sensors::image
