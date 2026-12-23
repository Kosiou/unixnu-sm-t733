"""Integrate the W9021 only in the isolated T733 secondary board."""
from pathlib import Path

HERE = Path(__file__).resolve().parent
PACKAGE = HERE.parents[1] / 'device/package'


def replace_once(source, key, value):
    if source.count(key) != 1:
        raise ValueError(f'Board source changed near {key!r}')
    return source.replace(key, value)


def touch_source():
    text = (PACKAGE / 'T733Touch.cpp').read_text()
    key = 'bool t733_touch_hid_start(void);'
    text = replace_once(text, key, key + '''
void t733_pen_start(uintptr_t gcc);
void t733_pen_display(bool awake);''')
    key = '\n        __atomic_store_n(&touchReady, 1u, __ATOMIC_RELEASE);'
    text = replace_once(text, key, key + '''
        if (!touchStop.stopping()) {
            t733_pen_start(board.gcc);
        }''')
    key = '    __atomic_store_n(&displayAwake, awake ? 1u : 0u, __ATOMIC_RELEASE);'
    return replace_once(text, key, key + '\n    t733_pen_display(awake);').encode()


def tlmm_source(cable):
    text = (PACKAGE / 'T733Tlmm.cpp').read_text()
    key = '    T733TlmmHandler handler;'
    text = replace_once(text, key, key + '\n    bool penReserved;')
    public = '''extern "C" int t733_tlmm_irq_register(unsigned pin, T733TlmmTrigger trigger,
    T733TlmmHandler handler, void *context)'''
    text = replace_once(text, public, '''static int registerIrq(unsigned pin, T733TlmmTrigger trigger,
    T733TlmmHandler handler, void *context, bool forPen)''')
    text = replace_once(text, '''    if (pins[pin].handler) {
        IOSimpleLockUnlockEnableInterrupt(lock, state);
        return -16;''', '''    if (pins[pin].handler || pins[pin].penReserved != forPen ||
        (forPen && (pin != 39 || (read(pin, 8) & kEnable) ||
                    (read(pin, 0) & ((15u << 2) | (1u << 9)))))) {
        IOSimpleLockUnlockEnableInterrupt(lock, state);
        return -16;''')
    key = '    write(pin, 0, read(pin, 0) & ~((15u << 2) | (1u << 9)));'
    text = replace_once(text, key, key.replace('(1u << 9)', '(1u << 9) | (forPen ? 3u : 0u)'))
    key = 'extern "C" void t733_tlmm_irq_mask(unsigned pin)'
    text = replace_once(text, key, public + '''
{
    return registerIrq(pin, trigger, handler, context, false);
}

''' + key)
    key = 'extern "C" void t733_tlmm_dump_stats(void)\n{'
    text = replace_once(text, key, 'extern "C" void t733_pen_dump(void);\n' + key + '\n    t733_pen_dump();')
    return text.encode() + b'\n' + cable + b'\n' + (HERE / 'PenPins.inc').read_bytes()


def return_header():
    # Stop on the return worker after radio cleanup and before reboot.
    # No changes to request validation, message framing or shutdown flags.
    text = (HERE.parent / 'usb-return02/Return.h').read_text()
    key = '    printf("T733 RETURN accepted\\n");'
    return replace_once(text, key, '''    extern void t733_pen_stop(void);
    t733_pen_stop();
''' + key).encode()


def assemble(dest, cable):
    package = dest / 'package'
    if package.resolve() != package or dest.name != 'board':
        raise ValueError('Expected a private board package')
    header = dest / 'drivers/NativeUsbDebug/Return.h'
    if (header.resolve() != header or header.stat().st_nlink != 1 or
            header.read_bytes() != (HERE.parent / 'usb-return02/Return.h').read_bytes()):
        raise ValueError('Expected a private copy of the return header')
    sources = {'T733Touch.cpp': touch_source(), 'T733Tlmm.cpp': tlmm_source(cable)}
    for name in sources:
        path = package / name
        if not path.is_symlink() or not path.samefile(PACKAGE / name):
            raise ValueError(f'Expected a board link for {name}')
    for name, data in sources.items():
        path = package / name
        path.unlink()
        with path.open('xb') as out:
            out.write(data)
    header.write_bytes(return_header())


def verify(tree, cable, kernel, names):
    package = tree / 'kits/gts7fewifi'
    if (package / 'T733Touch.cpp').read_bytes() != touch_source():
        raise ValueError('Wrong pen lifecycle integration')
    if (package / 'T733Tlmm.cpp').read_bytes() != tlmm_source(cable):
        raise ValueError('Wrong pen pin integration')
    required = {'_t733_pen_start', '_t733_pen_display', '_t733_pen_dump', '_t733_pen_stop',
                '_t733_pen_arm', '_t733_pen_prepare', '_t733_pen_restore',
                '_native_geni_i2c_start_gpio', '__GLOBAL__sub_I_T733PenHid.cpp',
                '__ZTV10T733PenHid'}
    if required - names:
        raise ValueError(f'Missing pen symbols {required - names}')
    for token in (b'T733 pen: handoff', b'T733 pen: limits', b'T733 pen: state=',
                  b'T733 pen: HID stage=%u match=%x polls=%u',
                  b'T733 pen: HID final reports=%u hover=%u contact=%u',
                  bytes.fromhex('05 0d 09 30 16 01 f0 26 ff 0f 95 01 81 02 05 01 09 32 15 00 26 ff 00'),
                  b'Samsung SM-T733 W9021 Pen', b't733-pen\0'):
        if token not in kernel:
            raise ValueError(f'Missing pen constant {token!r}')
