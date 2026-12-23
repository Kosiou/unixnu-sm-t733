#include "Wpss.h"
#include <cassert>
#include <cstring>
using namespace t733;
int main() {
    uint8_t item[340] = {0x24,0x53,0x4d,0x50,1,1,0,0,13,0,0,0,16};
    PeerState state{};
    auto read = [&] { return t733WpssPeer(item, sizeof(item), &state); };
    assert(read() && !state.ready() && state.features == 1);
    memcpy(item + 20, "wlan", 5);
    memcpy(item + 40, "slave-kernel", 13);
    item[14] = 2; item[56] = 2;
    assert(read() && state.present == 3 && state.ready());
    item[20] = 'x'; assert(read() && !state.ready());
    item[20] = 'w'; item[36] = 2; assert(read() && !state.ready());
    item[36] = 0; item[56] = 3; assert(read() && !state.ready());
    item[56] = 2; item[16] = 1; assert(read() && !state.ready());
    item[16] = 0; item[14] = 3; memcpy(item + 60, "wlan", 5);
    assert(!read());
    item[14] = 17; assert(!read());
    item[14] = 2; item[8] = 0; item[10] = 13; assert(!read());
    item[8] = 13; item[10] = 0; item[4] = 0; assert(!read());
    item[4] = 1; assert(!t733WpssPeer(item, 339, &state));
    assert(read() && state.ready());
}
