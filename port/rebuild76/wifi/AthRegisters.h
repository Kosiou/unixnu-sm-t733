#pragma once
#ifdef __cplusplus
extern "C" {
#endif
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
// One lifecycle owner. Supply matched, transport-validated request and reply
// from this boot only, after board init, WLAN_CFG and DMA readback.
// The query-only transport never calls this. Stop the rings before revoke.
bool t733_regs_activate(uint64_t base,unsigned length,bool init_done,bool configured,
                        const uint8_t *req,size_t req_len,const uint8_t *resp,size_t resp_len);
bool lx_os_regs_begin(const void *base,unsigned offset);
void lx_os_regs_end(void);
// False if a physical access is still executing. Never request OFF in that case.
bool t733_regs_revoke(void);
#ifdef __cplusplus
}
#endif
