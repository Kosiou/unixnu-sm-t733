/* Private T733 test build only. Included by the board's CDC driver.
 * Never accept a reset target, path or register value from the USB client. */
#include <sys/random.h>
#include <sys/reboot.h>
#include <corecrypto/cchmac.h>
#include <corecrypto/ccsha2.h>
#include "ReturnSecret.h"
#ifdef T733_WIFI_RETURN
#include "AthReturn.h"
#endif

static uint8_t return_nonce[16];
static uint64_t return_deadline;
static bool return_enabled, return_pending, return_used;
static volatile uint32_t return_armed;
extern int native_qcom_spmi_read(uint8_t, uint16_t, void *, size_t);
extern int native_qcom_spmi_update8(uint8_t, uint16_t, uint8_t, uint8_t);
extern int t733_return_commit(void);

static void return_hex(char *out, const uint8_t *in, unsigned len)
{
    const char *digits = "0123456789abcdef";
    for (unsigned i = 0; i < len; ++i) {
        out[2*i] = digits[in[i] >> 4];
        out[2*i+1] = digits[in[i] & 15];
    }
    out[2*len] = 0;
}

/* PMK8350 SDAM2 restart_reason, the low bit belongs to another consumer.
 * Only replace an idle or Samsung NORMALBOOT reason. The SPMI driver
 * checks EE ownership and holds its bus lock over the masked update. */
static bool return_idle(uint8_t raw)
{
    return (raw >> 1) == 0 || (raw >> 1) == 0x14;
}

/* Called in a sleepable IOKit shutdown notification after storage drains.
 * Never take the SPMI lock in the interrupts-off PSCI callback. */
int t733_return_commit(void)
{
    uint8_t old = 0, check = 0;
    if (!os_atomic_cmpxchg(&return_armed, 1, 0, acq_rel)) return 0;
    if (panicking || !get_system_inshutdown() ||
        native_qcom_spmi_read(0, 0x7148, &old, 1) || !return_idle(old)) return -1;
    if (native_qcom_spmi_update8(0, 0x7148, 0xfe, 0x02)) return -2;
    if (native_qcom_spmi_read(0, 0x7148, &check, 1) ||
        check != (uint8_t)((old & 1) | 2)) return -3;
    return 1;
}

static void return_worker(void *arg __unused, wait_result_t wake_result __unused)
{
    uint8_t prior = 0;
    int result = native_qcom_spmi_read(0, 0x7148, &prior, 1);
    printf("T733 RETURN PMK8350 read=%d reason=%u\n", result, (unsigned)(prior >> 1));
    if (result || !return_idle(prior) || get_system_inshutdown() || panicking) {
        printf("T733 RETURN stopped\n");
        return;
    }
#ifdef T733_WIFI_RETURN
    // Do not hold a USB, GLINK or station lock while the owner drains.
    enum t733_return_state radio = t733_radio_request();
    if (radio == T733_RADIO_WAIT) {
        printf("T733 RETURN draining wifi\n");
        uint64_t stop_by;
        clock_interval_to_deadline(180, NSEC_PER_SEC, &stop_by);
        while (radio == T733_RADIO_WAIT) {
            if (panicking || get_system_inshutdown() || mach_absolute_time() >= stop_by) {
                printf("T733 RETURN stopped wifi timeout\n");
                return;
            }
            uint64_t tick;
            clock_interval_to_deadline(50, NSEC_PER_MSEC, &tick);
            (void)assert_wait_deadline(&return_pending, THREAD_UNINT, tick);
            thread_block(THREAD_CONTINUE_NULL);
            radio = t733_radio_request();
        }
        if (mach_absolute_time() >= stop_by) {
            printf("T733 RETURN stopped wifi timeout\n");
            return;
        }
    }
    // Recheck after waiting. The firmware or a normal shutdown may have
    // changed the restart reason while the USB worker was asleep.
    if (radio != T733_RADIO_SAFE || panicking || get_system_inshutdown() ||
        native_qcom_spmi_read(0, 0x7148, &prior, 1) || !return_idle(prior)) {
        printf("T733 RETURN stopped wifi or reason\n");
        return;
    }
#endif
    printf("T733 RETURN accepted\n");
    uint64_t limit;
    clock_interval_to_deadline(750, NSEC_PER_MSEC, &limit);
    (void)assert_wait_deadline(&return_pending, THREAD_UNINT, limit);
    thread_block(THREAD_CONTINUE_NULL);
    if (!get_system_inshutdown() && !panicking) {
        os_atomic_store(&return_armed, 1, release);
        int error = reboot_kernel(RB_AUTOBOOT, NULL);
        os_atomic_store(&return_armed, 0, release);
        printf("T733 RETURN stopped error=%d\n", error);
    }
}

static void return_command(const char *cmd)
{
    if (!return_enabled || return_used || get_system_inshutdown() || panicking) {
        printf("T733 RETURN unavailable\n");
        return;
    }
    if (!strcmp(cmd, "return challenge")) {
        char nonce[33];
        read_random(return_nonce, sizeof(return_nonce));
        return_hex(nonce, return_nonce, sizeof(return_nonce));
        clock_interval_to_deadline(8, NSEC_PER_SEC, &return_deadline);
        printf("T733 RETURN v1 %s\n", nonce);
        return;
    }
    uint64_t until = return_deadline;
    return_deadline = 0;
    if (until && mach_absolute_time() < until && !strncmp(cmd, "return recovery ", 16) &&
        strlen(cmd) == 80) {
        uint8_t tag[32];
        char expected[65];
        cchmac(ccsha256_di(), sizeof(return_key), return_key,
               sizeof(return_nonce), return_nonce, tag);
        return_hex(expected, tag, sizeof(tag));
        if (timingsafe_bcmp(expected, cmd + 16, 64) == 0) {
            return_used = true;
            return_pending = true;
            return;
        }
    }
    printf("T733 RETURN denied\n");
}
