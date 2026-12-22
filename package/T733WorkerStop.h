// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <IOKit/IOService.h>
#include <IOKit/IOMessage.h>
#include <IOKit/pwr_mgt/RootDomain.h>
#include <kern/clock.h>
#include <kern/sched_prim.h>
#include <kern/thread.h>
#include <sys/reboot.h>

namespace {

// Each worker owns a static instance and a boot-lifetime wait channel.
// Install after IOBSD. The priority callback never waits for the worker or
// touches its bus, IRQ or service. Normal sleep does not stop a worker.
struct T733WorkerStop {
    uint32_t *pending;
    uint32_t requested;
    IONotifier *interest;

    static IOReturn message(void *target, void *, UInt32 type, IOService *, void *, vm_size_t)
    {
        if (type != kIOMessageSystemPagingOff && type != kIOMessageSystemWillPowerOff &&
            type != kIOMessageSystemWillRestart) {
            return kIOReturnUnsupported;
        }
        auto *owner = static_cast<T733WorkerStop *>(target);
        if (get_system_inshutdown() &&
            !__atomic_exchange_n(&owner->requested, 1u, __ATOMIC_ACQ_REL)) {
            thread_wakeup(reinterpret_cast<event_t>(owner->pending));
        }
        return kIOReturnSuccess;
    }

    bool watch(uint32_t &channel)
    {
        pending = &channel;
        interest = registerPrioritySleepWakeInterest(message, this);
        return interest != nullptr;
    }

    bool stopping() const
    {
        // Covers late registration and the window before PagingOff.
        return __atomic_load_n(&requested, __ATOMIC_ACQUIRE) || get_system_inshutdown();
    }

    void wait(unsigned milliseconds) const
    {
        auto event = reinterpret_cast<event_t>(pending);
        if (!milliseconds && !interest) {
            // Only a failed registration needs a fallback for an idle IRQ.
            milliseconds = 1000;
        }
        if (milliseconds) {
            uint64_t deadline;
            clock_interval_to_deadline(milliseconds, NSEC_PER_MSEC, &deadline);
            assert_wait_deadline(event, THREAD_UNINT, deadline);
        } else {
            assert_wait(event, THREAD_UNINT);
        }
        // An IRQ or a shutdown can arrive before publication of the wait.
        if (__atomic_load_n(pending, __ATOMIC_ACQUIRE) || stopping()) {
            clear_wait(current_thread(), THREAD_AWAKENED);
        }
        thread_block(THREAD_CONTINUE_NULL);
    }
};

} // namespace
