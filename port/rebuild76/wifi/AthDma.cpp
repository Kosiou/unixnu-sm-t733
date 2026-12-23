#include "AthDma.h"
#include "DmaTables.h"
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wmissing-designated-field-initializers"
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOLib.h>
#include <kern/task.h>
#include <mach/vm_param.h>
#include <vm/memory_types.h>
#pragma clang diagnostic pop
extern "C" uint64_t gPhysBase,gPhysSize;
extern "C" unsigned int pmap_cache_attributes(ppnum_t);
namespace {
using Tables=t733::DmaTables;
struct Owner {
    IOBufferMemoryDescriptor *memory;
    bool prepared;
    void *ptr;
    bool allocate(unsigned bytes,IOOptionBits cache){
        const IOOptionBits flags=static_cast<IOOptionBits>(kIODirectionInOut) |
            static_cast<IOOptionBits>(kIOMemoryMapperNone)|cache;
        memory=IOBufferMemoryDescriptor::inTaskWithOptions(kernel_task,flags,bytes,Tables::page);
        if(!memory || memory->getLength()!=bytes || memory->prepare()!=kIOReturnSuccess)return false;
        prepared=true;
        ptr=memory->getBytesNoCopy();
        if(!ptr || reinterpret_cast<uintptr_t>(ptr)%Tables::page)return false;
        bzero(ptr,bytes);
        return true;
    }
    uint64_t frame(unsigned i,unsigned cache) const{
        IOByteCount length=0;
        const uint64_t pa=memory->getPhysicalSegment(i*Tables::page,&length,kIOMemoryMapperNone);
        if(length<Tables::page || pa<gPhysBase || pa-gPhysBase>=gPhysSize ||
           gPhysSize-(pa-gPhysBase)<Tables::page || pa>=Tables::limit || pa%Tables::page)return 0;
        if((pmap_cache_attributes(static_cast<ppnum_t>(pa/Tables::page))&VM_WIMG_MASK)!=cache)return 0;
        return pa;
    }
    void release(){
        if(prepared)memory->complete();
        if(memory)memory->release();
        *this=Owner{};
    }
};
Owner data,tables;
uint64_t root;
enum Phase:unsigned{Empty,Built,Armed,Published,Stopped};
unsigned phase;
unsigned load(){return __atomic_load_n(&phase,__ATOMIC_ACQUIRE);}
void save(unsigned value){__atomic_store_n(&phase,value,__ATOMIC_RELEASE);}
constexpr unsigned tableBytes=Tables::tablePages*Tables::page;
}
bool t733_dma_prepare(void){
    if(load()!=Empty || PAGE_SIZE!=Tables::page)return false;
    auto *scratch=static_cast<Tables::Scratch *>(IOMalloc(sizeof(Tables::Scratch)));
    if(!scratch)return false;
    bool ok=tables.allocate(tableBytes,kIOMapCopybackCache) &&
            data.allocate(Tables::bytes,kIOMapWriteCombineCache);
    if(ok){
        auto page=[](unsigned i){return tables.frame(i,VM_WIMG_COPYBACK);};
        auto pool=[](unsigned i){return data.frame(i,VM_WIMG_WCOMB);};
        auto *dest=static_cast<uint64_t *>(tables.ptr);
        root=page(0);
        ok=root && Tables::build(dest,tableBytes,*scratch,page,pool) &&
           root==page(0) && Tables::verify(dest,tableBytes,page,pool);
        if(ok){
            for(unsigned offset=0;offset<tableBytes;offset+=64)
                __asm__ volatile("dc cvac, %0"::"r"(reinterpret_cast<uintptr_t>(dest)+offset):"memory");
            __asm__ volatile("dsb sy":::"memory");
        }
    }
    IOFree(scratch,sizeof(Tables::Scratch));
    if(ok)save(Built);
    else {data.release();tables.release();root=0;}
    return ok;
}
void t733_dma_discard_inactive(void){
    if(load()!=Built)return;
    tables.release();data.release();root=0;save(Empty);
}
bool t733_dma_empty(void){
    return load()==Empty && !root && !tables.memory && !data.memory;
}
bool t733_dma_stopped(uint64_t physical){
    return load()==Stopped && root && physical==root && tables.memory && data.memory &&
           tables.prepared && data.prepared && tables.ptr && data.ptr;
}
uint64_t t733_dma_arm(void){
    if(load()!=Built)return 0;
    save(Armed);
    return root;
}
bool t733_dma_publish(uint64_t verified_root){
    if(load()!=Armed || !root || root!=verified_root)return false;
    save(Published);return true;
}
bool t733_dma_ready(void){return load()==Published;}
void t733_dma_stop(void){
    if(load()==Armed || load()==Published)save(Stopped);
}
extern "C" void *lx_os_radio_memory(unsigned long length,unsigned long long *address){
    if(!address)return nullptr;
    *address=0;
    if(length!=Tables::bytes || !t733_dma_ready())return nullptr;
    *address=Tables::start;
    return data.ptr;
}
