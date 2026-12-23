"""Compare T733 ACPI and DT wiring and the static SE7 clock choices, offline."""
import json
import re
import subprocess
from bt_board import ROOT, report

SAMSUNG = ROOT.parent / 'android_kernel_samsung_sm7325'


def device(text, name):
    # These two only contain methods, not other devices. Keep the comparisons
    # inside the requested scope, never another QUP controller's resources.
    bodies = re.findall(r'^        Device \(' + name + r'\)\n(.*?)^        \}$', text, re.M | re.S)
    if len(bodies) != 1:
        raise ValueError('No unique ' + name)
    return ' '.join(re.sub(r'//[^\n]*', '', bodies[0]).split())


def acpi(board):
    text = (ROOT / 'work/pen-refs/t733-aloha.dsl').read_text()
    if 'KodiakPkg/Device/samsung-gts7fewifi/ACPI/DSDT.aml' not in text[:500]:
        raise ValueError('Wrong Aloha DSDT')
    uart, bt = device(text, 'UAR8'), device(text, 'BTH0')
    number = r'(0x[0-9A-Fa-f]+)'
    def value(body, prefix):
        values = re.findall(prefix + number, body)
        if len(values) != 1:
            raise ValueError('Ambiguous ACPI field')
        return int(values[0], 16)
    base = value(uart, r'Memory32Fixed \(ReadWrite, ')
    size = value(uart, r'Memory32Fixed \(ReadWrite, 0x[0-9A-F]+, ')
    irq = value(uart, r'Interrupt \(ResourceConsumer, Level, ActiveHigh, Exclusive, ,, \) \{ ')
    wake = value(uart, r'GpioInt \(Edge, ActiveLow, Exclusive, PullDown, [^{}]*\{ ')
    enable = value(bt, r'GpioIo \(Exclusive, PullDown, [^{}]*\{ ')
    speed = value(bt, r'UartSerialBusV2 \(')
    wiring = board['uart']
    if ('"QUP_0_SE_7,4W,BT"' not in uart or '"QCOM0A6B"' not in bt or
            'DataBitsEight, StopBitsOne, 0xC0, LittleEndian, ParityTypeNone, FlowControlHardware,' not in bt or
            r'"\\_SB.UAR8"' not in bt or (base, size, irq, wake, enable) != (
                int(wiring['base'], 16), int(wiring['length'], 16),
                wiring['intid'], wiring['wake_gpio'], board['gpios']['bt-reset'])):
        raise ValueError('ACPI and DT wiring mismatch')
    return dict(controller='UAR8', consumer='BTH0', se=7, base=hex(base), size=hex(size),
                intid=irq, enable_gpio=enable, wake_gpio=wake, wake_acpi='falling',
                wake_dt='high', serial_resource_baud=speed, framing='8N1', hardware_flow=True)


def static_rates():
    cfg = subprocess.check_output([SAMSUNG/'scripts/extract-ikconfig',
                                   ROOT/'inputs/T733XXS9DYF1/boot.img']).splitlines()
    if not all(line in cfg for line in (b'CONFIG_MSM_GENI_SE=y', b'CONFIG_SERIAL_MSM_GENI=y',
               b'CONFIG_SERIAL_MSM_GENI_HALF_SAMPLING=y', b'# CONFIG_BT_HCIUART is not set',
               b'CONFIG_MSM_BT_POWER=m')):
        raise ValueError('Unknown stock kernel setup')
    gcc = (SAMSUNG/'drivers/clk/qcom/gcc-yupik.c').read_text()
    root = gcc.split('static struct clk_rcg2 gcc_qupv3_wrap0_s7_clk_src = {')[1].split('\n};')[0]
    if ('.freq_tbl = ftbl_gcc_qupv3_wrap0_s2_clk_src,' not in root or
            '.cmd_rcgr = 0x17860,' not in root):
        raise ValueError('Unknown SE7 root')
    table = gcc.split('static const struct freq_tbl ftbl_gcc_qupv3_wrap0_s2_clk_src[] = {')[1].split('\n};')[0]
    rates = [int(rate) for rate in re.findall(r'\bF\((\d+),', table)]
    if not rates or rates != sorted(set(rates)) or table.count('F(') != len(rates):
        raise ValueError('Ambiguous static rates')
    return rates


def exact_choices(baud, rates):
    # The stock termios path uses 32 / 2 samples per bit. Retain only
    # exact divisors. DFS and the live HAL choice remain unobserved.
    target = baud * 16
    return dict(baud=baud, exact=[dict(hz=hz, divider=hz // target)
                                  for hz in rates if hz % target == 0 and 0 < hz // target < 4096])


if __name__ == '__main__':
    board = report()
    resources = acpi(board)
    rates = static_rates()
    print(json.dumps(dict(acpi=resources, stock_dt_count=board['overlays'], samples_per_bit=16,
                          candidates=[exact_choices(n, rates) for n in
                                      (resources['serial_resource_baud'], 3000000, 3200000, 4000000)],
                          live_rate_verified=False, hci_transport_verified=False), indent=2))
