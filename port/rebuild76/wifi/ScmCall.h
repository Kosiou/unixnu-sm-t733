// WPSS09. Keep the original request arguments across interrupted calls.
// The continuation value is opaque and must never be logged.
#pragma once
#include <stdint.h>
namespace t733 {
namespace scmcall {
constexpr unsigned maxResumes=4096, maxBusyRetries=20;
struct Reply {uint64_t status, value, token;};
struct Result {
    int32_t transport, value;
    unsigned resumes, retries;
    bool pending() const {return transport==1;}
    bool success() const {return transport==0 && value==0;}
};
template<class Invoke,class Sleep>
Result run(uint32_t initial,Invoke invoke,Sleep sleep) {
    Result out{};
    uint64_t function=initial, token=0;
    for (;;) {
        const Reply r=invoke(function,token);
        out.transport=int32_t(r.status);
        if (r.status==1) {
            if (out.resumes==maxResumes) return out;
            ++out.resumes;
            function=1;
            token=r.token;
            continue;
        }
        if (out.transport==-12 && out.retries<maxBusyRetries) {
            ++out.retries;
            function=initial;
            token=0;
            sleep(30);
            continue;
        }
        if (!out.transport) out.value=int32_t(r.value);
        return out;
    }
}
}
}
