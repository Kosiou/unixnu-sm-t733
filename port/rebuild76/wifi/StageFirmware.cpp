// Assemble the stock file-backed segments into a host scratch buffer only.
// The independent metadata must still be authenticated by the platform.
#include "Wpss.h"
namespace t733 {
extern "C" bool wpssScratchImage(const uint8_t *mdt, uint32_t bytes,
                                const uint8_t *const blobs[8], const uint32_t sizes[8],
                                uint8_t *dest, uint32_t capacity) {
    constexpr uint32_t span=0x1900000;
    Segment layout[7]{};
    if (!dest || !blobs || capacity!=span ||
        !t733WpssLayout(mdt,bytes,sizes,0x9ae00000,span,layout)) return false;
    uintptr_t target=uintptr_t(dest);
    if (target>UINTPTR_MAX-span) return false;
    for (unsigned i=0;i<8;++i) {
        uintptr_t src=uintptr_t(blobs[i]);
        if (!src || src>UINTPTR_MAX-sizes[i] ||
            (src<target+span && target<src+sizes[i])) return false;
    }
    for (uint32_t i=0;i<bytes;++i) {
        if (mdt[i]!=(i<sizes[0]?blobs[0][i]:blobs[1][i-sizes[0]])) return false;
    }
    for (uint32_t i=0;i<span;++i) dest[i]=0;
    for (unsigned i=0;i<6;++i)
        for (uint32_t j=0;j<layout[i].fileBytes;++j)
            dest[layout[i].offset+j]=blobs[i+2][j];
    return true;
}
}
