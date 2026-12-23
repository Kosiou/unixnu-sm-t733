#include "ScmCall.h"
#include <cassert>
using namespace t733::scmcall;
int main() {
    constexpr uint32_t start=0x42000201;
    constexpr uint64_t high=1ULL<<48;
    for(unsigned n=0;n<=maxResumes+1;++n) {
        unsigned calls=0;
        auto r=run(start,[&](uint64_t f,uint64_t token)->Reply {
            assert(f==(calls?1:start) && token==(calls?high+calls:0));
            if (calls++<n) return {1,99,high+calls};
            return {0,0,0};
        },[](unsigned){assert(false);});
        assert(r.success()==(n<=maxResumes) && r.pending()==(n>maxResumes));
        assert(calls==1+r.resumes && !r.retries);
    }
    for(unsigned n=0;n<=maxBusyRetries+1;++n) {
        unsigned calls=0, sleeps=0;
        auto r=run(start,[&](uint64_t f,uint64_t token)->Reply {
            if (!(calls++%2)) {
                assert(f==start && token==0);
                return {1,0,high};
            }
            assert(f==1 && token==high);
            if (sleeps<n) return {uint64_t(-12),1,high};
            return {0,0,0};
        },[&](unsigned ms){assert(ms==30);++sleeps;});
        assert(r.retries==sleeps && r.resumes==1+sleeps && calls==2*r.resumes);
        assert(r.success()==(n<=maxBusyRetries) && !r.pending());
        assert(r.transport==(n>maxBusyRetries?-12:0));
    }
    const Reply errors[]={{0,7,0},{uint64_t(-2),0,0}};
    for(Reply reply : errors) {
        unsigned calls=0;
        auto r=run(start,[&](uint64_t,uint64_t){++calls;return reply;},[](unsigned){assert(false);});
        assert(!r.success() && !r.pending() && calls==1);
        assert(r.transport==int32_t(reply.status) && r.value==int32_t(reply.value));
    }
}
