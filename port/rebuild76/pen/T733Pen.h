// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "W9021.h"

namespace T733Pen {

// This ID is local to the W9021 device.
constexpr uint8_t reportId = 5;
struct Report {
    uint8_t bytes[11];
};

bool supported(const W9021::Limits &limits);
Report position(const W9021::Limits &limits, const W9021::Sample &point, unsigned transform);
Report release(const Report &previous);

enum class HidStage : unsigned {
    Ready, Abi, Personality, PreLoad, PostLoad, Parent, Allocate, Init, Attach,
    Start, Binding, Stopping
};
enum HidMatch : unsigned {
    Descriptor = 1, InputLength = 2, PenUsage = 4, Product = 8,
    EventDriver = 16, DriverUsage = 32, OneStylus = 64, SingleDispatch = 128,
    Compatible = Descriptor | InputLength | PenUsage | Product | EventDriver |
        DriverUsage | OneStylus | SingleDispatch
};
HidStage startHid();
unsigned binding();
uint32_t publish(const Report &report);

} // namespace T733Pen

extern "C" void t733_pen_start(uintptr_t gcc);
extern "C" void t733_pen_display(bool awake);
extern "C" void t733_pen_dump(void);
extern "C" void t733_pen_stop(void);
