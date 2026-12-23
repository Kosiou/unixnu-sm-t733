// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
#define T733_ADC7_INFO 1
extern "C" void t733_adc7_observe(void);
extern "C" void t733_adc7_sample(uint8_t sid, const uint8_t (&initial)[4], unsigned mode);

#define T733_ADC7_CELL 1
struct T733CellReading {
    uint32_t sequence;
    int32_t deciC;
    bool valid;
};
// Called only by the power-source worker. False means no update is due.
extern "C" bool t733_adc7_cell(T733CellReading *reading);

namespace t733::adc7 {
// The only pin writable in mode 3 is the board's dedicated chg_thm input.
// attempted remains true if the bus failed after the write was submitted.
struct ChargerPin {
    bool attempted, confirmed;
    int enter();
    int leave();
};
bool cellInputReady();
}
