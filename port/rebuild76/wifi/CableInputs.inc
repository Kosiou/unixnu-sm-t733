// In the board's existing TLMM owner. No gpio requests or configuration changes.
// A non-GPIO or output pin never contributes a cable level.
extern "C" int t733_cable_inputs(void)
{
    if (!ready(18) || !ready(19)) return -1;
    IOInterruptState state = IOSimpleLockLockDisableInterrupt(lock);
    unsigned a = read(18, 0), b = read(19, 0);
    int result = -2;
    if (!pins[18].handler && !pins[19].handler && !((a | b) & ((15u << 2) | (1u << 9)))) {
        result = (read(18, 4) & 1) | ((read(19, 4) & 1) << 1);
        if (a != read(18, 0) || b != read(19, 0)) result = -3;
    }
    IOSimpleLockUnlockEnableInterrupt(lock, state);
    return result;
}
