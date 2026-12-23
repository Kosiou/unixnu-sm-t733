// SM-T733 T733XXS9DYF1 WPSS split ELF layout. No MMIO, allocation or firmware execution.
// Structural validation only. Platform firmware authentication remains required.
#include "Wpss.h"

namespace t733 {
static uint32_t le32(const uint8_t *p) {
    return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}

// The caller must ignore output on failure. The first two entries are metadata.
// WPSS has six file-backed load segments and a final zero-fill segment.
extern "C" bool t733WpssLayout(const uint8_t *mdt, uint32_t bytes, const uint32_t sizes[8],
                               uint32_t base, uint32_t span, Segment out[7]) {
    constexpr uint32_t table = 52, stride = 32, entries = 9, header = table + stride * entries;
    if (!mdt || !sizes || !out || bytes < header || !span || (base & 4095) ||
        uint64_t(base) + span > (1ULL << 32)) return false;
    if (le32(mdt) != 0x464c457f || mdt[4] != 1 || mdt[5] != 1 || mdt[6] != 1 ||
        le32(mdt + 16) != ((164u << 16) | 2) || le32(mdt + 20) != 1 ||
        le32(mdt + 28) != table || le32(mdt + 40) != ((stride << 16) | table) ||
        (le32(mdt + 44) & 0xffff) != entries) return false;
    const uint8_t *a = mdt + table, *b = a + stride;
    if (le32(a) || le32(b) || sizes[0] != header || le32(a + 16) != header ||
        !sizes[1] || sizes[1] != bytes - header || le32(b + 16) != sizes[1] ||
        (le32(b + 24) & (7u << 24)) != (2u << 24)) return false;
    const uint32_t origin = le32(b + stride + 12);
    if (origin != le32(mdt + 24) || (origin & 4095)) return false;
    uint32_t end = 0;
    for (uint32_t i = 2; i < entries; ++i) {
        const uint8_t *ph = a + i * stride;
        uint32_t phys = le32(ph + 12), file = le32(ph + 16), mem = le32(ph + 20);
        uint32_t flags = le32(ph + 24);
        if (le32(ph) != 1 || !(flags & (1u << 27)) ||
            (flags & (7u << 24)) == (2u << 24) || phys < origin ||
            uint64_t(phys) + mem > (1ULL << 32)) return false;
        uint32_t off = phys - origin;
        if ((off & 4095) || !mem || file > mem || off < end || off >= span || mem > span - off)
            return false;
        if (i == 8 ? file != 0 : (!file || file != sizes[i])) return false;
        if (i == 2 && !(flags & 1)) return false;
        out[i - 2] = {off, file, mem};
        end = off + mem;
    }
    return end == span;
}
} // namespace t733
