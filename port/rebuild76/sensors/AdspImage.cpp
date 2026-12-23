// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "AdspImage.h"

namespace t733::sensors::image {
namespace {
uint32_t read32(const uint8_t *p)
{
    return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
}
} // namespace

// Pack the split files in program-header order, skipping zero-length files.
// Neither file data nor the end of a segment may be rounded to a page.
extern "C" unsigned t733_adsp_layout(Image *result)
{
    constexpr unsigned table = 52, stride = 32, entries = segmentCount + 2;
    constexpr unsigned header = table + stride * entries;
    static_assert(entries == 36 && header == 1204);
    const uintptr_t start = reinterpret_cast<uintptr_t>(t733_adsp_stock);
    const uintptr_t end = reinterpret_cast<uintptr_t>(t733_adsp_end);
    if (!result || !start || (start & 4095) || end < start || end - start != packedBytes) return 1;
    const auto *p = t733_adsp_stock;
    if (read32(p) != 0x464c457f || p[4] != 1 || p[5] != 1 || p[6] != 1 ||
        read32(p+16) != ((164u << 16) | 2) || read32(p+20) != 1 || read32(p+28) != table ||
        read32(p+40) != ((stride << 16) | table) || (read32(p+44) & 0xffff) != entries) return 2;
    const auto *a = p + table, *b = a + stride;
    if (read32(a) || read32(b) || read32(a+16) != header || read32(b+16) != metadata - header ||
        ((read32(a+24) >> 24) & 7) != 7 || ((read32(b+24) >> 24) & 7) != 2) return 3;
    const uint32_t origin = read32(p+24);
    if (origin & 4095) return 4;
    Image image {};
    uint32_t prev = 0, source = metadata, zeros = 0;
    for (unsigned i = 2; i < entries; ++i) {
        const auto *h = a + stride*i;
        const uint32_t phys = read32(h+12), file = read32(h+16), size = read32(h+20);
        const uint32_t flags = read32(h+24), alignment = read32(h+28);
        if (read32(h) != 1 || !(flags & (1u << 27)) || ((flags >> 24) & 7) == 2 ||
            phys < origin || !size || file > size || uint64_t(phys) + size > (1ULL << 32) ||
            (alignment != 4096 && alignment != 1048576) || ((i == 28 || i == 35) != !file)) return 5;
        const uint32_t off = phys - origin;
        if (off < prev || off >= span || size > span - off || file > packedBytes - source ||
            (i == 2 && (off || !(flags & 1)))) return 6;
        image.segments[i-2] = {off, source, file, size};
        image.holes += off - prev;
        image.parts += file != 0;
        image.subpage += (off & 4095) != 0;
        source += file;
        zeros += size - file;
        prev = off + size;
    }
    if (prev != span || source != packedBytes || zeros != zeroBytes || image.parts != 32 ||
        image.subpage != 6 || image.holes != span - dataBytes - zeros) return 7;
    *result = image;
    return 0;
}
} // namespace t733::sensors::image
