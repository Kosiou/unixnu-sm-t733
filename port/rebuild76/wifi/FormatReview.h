// Offline snapshot comparison only. Do not expose register contents or
// infer the failing field from a WPSS27 error code. Requires two snapshots.
#pragma once
#include <stdint.h>

enum t733_change {
    T733_DIFF_KIND=1u, T733_DIFF_WIDTH=2u, T733_DIFF_CONTROL=4u,
    T733_DIFF_TCR2=8u, T733_DIFF_TCR=16u, T733_DIFF_MAIR0=32u,
    T733_DIFF_MAIR1=64u, T733_DIFF_TTBR0=128u, T733_DIFF_TTBR1=256u,
    T733_DIFF_UNVERIFIED=512u
};
struct t733_review_sample {
    uint32_t kind,width;
    struct t733_format_image image;
    bool stable;
};
static inline unsigned t733_changes(const struct t733_review_sample *before,
                                    const struct t733_review_sample *after){
    if(!before || !after || !before->stable || !after->stable)return T733_DIFF_UNVERIFIED;
    unsigned result=0;
    if(before->kind!=after->kind)result|=T733_DIFF_KIND;
    if(before->width!=after->width)result|=T733_DIFF_WIDTH;
    if(before->image.ctl!=after->image.ctl)result|=T733_DIFF_CONTROL;
    if(before->image.high!=after->image.high)result|=T733_DIFF_TCR2;
    if(before->image.low!=after->image.low)result|=T733_DIFF_TCR;
    if(before->image.mair0!=after->image.mair0)result|=T733_DIFF_MAIR0;
    if(before->image.mair1!=after->image.mair1)result|=T733_DIFF_MAIR1;
    if(before->image.root0!=after->image.root0)result|=T733_DIFF_TTBR0;
    if(before->image.root1!=after->image.root1)result|=T733_DIFF_TTBR1;
    return result;
}
