// T733 WCN6750. Build a private, inactive 4 KiB stage-1 table from owned pages.
// No MMIO. Never rebuild or modify a table reachable by a running device.
#pragma once
#include <stdint.h>
#include <stddef.h>
namespace t733 {
struct DmaTables {
    static constexpr unsigned page=4096,entries=512,bytes=44u<<20;
    static constexpr unsigned frames=bytes/page,leaves=frames/entries,tablePages=2+leaves;
    static constexpr unsigned words=tablePages*entries;
    static constexpr uint64_t start=0xa0000000ULL,end=start+bytes,limit=1ULL<<36;
    // MAIR index 0 NC, outer shareable, RW, unprivileged, AF, nG, PXN and UXN.
    static constexpr uint64_t attrs=(3ULL<<53)|(1u<<11)|(1u<<10)|(2u<<8)|(1u<<6)|3;
    static_assert(frames%entries==0 && start%(page*entries)==0 && end<=0xb0000000ULL);
    static_assert(start>>30 == (end-1)>>30);
    // Open addressing is bounded by the number of pages already entered.
    struct Scratch {
        uint32_t slots[32768];
        void reset(){for(auto &s:slots)s=0;}
        bool add(uint64_t pa){
            if(pa<0x80000000ULL || pa>=limit || pa%(uint64_t)page)return false;
            const uint32_t frame=static_cast<uint32_t>(pa/page);
            unsigned index=(frame*2654435761u)>>17;
            for(unsigned n=0;n<=frames+tablePages;++n,index=(index+1)&32767){
                if(slots[index]==frame)return false;
                if(!slots[index]){slots[index]=frame;return true;}
            }
            return false;
        }
    };
    // Table and pool pages are enumerated by the caller from prepared, non-pageable
    // IOBufferMemoryDescriptors. The radio gets no mapping of the tables themselves.
    template<class Tables,class Pool> static bool build(uint64_t *dest,size_t length,
            Scratch &scratch,Tables table,Pool buffer){
        if(!dest || length!=words*sizeof(uint64_t) || reinterpret_cast<uintptr_t>(dest)%page)return false;
        for(unsigned i=0;i<words;++i)dest[i]=0;
        scratch.reset();
        uint64_t next[tablePages]{};
        for(unsigned i=0;i<tablePages;++i){
            next[i]=table(i);
            if(!scratch.add(next[i]))return false;
        }
        for(unsigned i=0;i<frames;++i){
            const uint64_t pa=buffer(i);
            if(!scratch.add(pa)){
                for(unsigned j=0;j<i;++j)dest[2*entries+j]=0;
                return false;
            }
            dest[2*entries+i]=pa|attrs;
        }
        for(unsigned i=0;i<leaves;++i)
            dest[entries+((start>>21)&511)+i]=next[i+2]|3;
        dest[start>>30]=next[1]|3;
        return true;
    }
    template<class Tables,class Pool> static bool verify(const uint64_t *t,size_t length,
            Tables table,Pool buffer){
        if(!t || length!=words*sizeof(uint64_t) || reinterpret_cast<uintptr_t>(t)%page)return false;
        const unsigned l2=(start>>21)&511;
        for(unsigned i=0;i<entries;++i){
            if(t[i]!=(i==start>>30?(table(1)|3):0))return false;
            if(t[entries+i]!=((i>=l2 && i<l2+leaves)?(table(2+i-l2)|3):0))return false;
        }
        for(unsigned i=0;i<frames;++i)if(t[2*entries+i]!=(buffer(i)|attrs))return false;
        return true;
    }
};
}
