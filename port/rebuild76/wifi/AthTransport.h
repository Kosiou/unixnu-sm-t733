#pragma once
#ifdef __cplusplus
extern "C" {
#endif
#include <sys/hakios.qrtr.h>
// A single owner services GLINK. Call announce/deliver only on that worker,
// after validating the QRTR envelope and returning the RX intent. The worker
// owns the buffer filled by take() until GLINK has acknowledged delivery.
const struct hakios_qrtr_ops *t733_wlfw_ops(void);
void lx_os_wlfw_quiesce(void);
int t733_wlfw_announce(unsigned service,unsigned instance,unsigned node,unsigned port);
int t733_wlfw_take(void *out,size_t capacity);
int t733_wlfw_deliver(unsigned node,unsigned port,const void *data,size_t n);
#ifdef __cplusplus
}
#endif
