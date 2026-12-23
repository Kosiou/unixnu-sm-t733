"""Resolve the T733 high-speed serial controller in paired recovery. No UART I/O."""
import json
import runpy

from bt_board import ROOT, report

DT = runpy.run_path(str(ROOT / 'rebuild76/sensors/recovery_dt.py'))
UART = '/soc/qcom,qup_uart@99c000'
POWER = '/soc/bt_wcn6750'


def stock():
    board = report()
    if board['uart']['node'] != UART:
        raise ValueError('Unexpected serial controller')
    supplies = [f'qcom,bt-vdd-{user}-{key}' for rail in board['rails'].values()
                for user in rail['bluetooth'] for key in ('supply', 'config')]
    fields = {
        '/aliases': 'hsuart0 serial0',
        UART: ('compatible reg reg-names status interrupts-extended clocks clock-names '
               'qcom,wakeup-byte qcom,wrapper-core pinctrl-names pinctrl-0 pinctrl-1 pinctrl-2 pinctrl-3'),
        POWER: ('compatible pinctrl-names pinctrl-0 qcom,bt-reset-gpio qcom,bt-sw-ctrl-gpio '
                'qcom,wl-reset-gpio ' + ' '.join(supplies)),
        '/soc/qcom,wcn6750': 'vdd-cx-mx-supply vdd-1.8-xo-supply vdd-1.3-rfa-supply',
    }
    return DT['stock_fields'](fields)


# Resolve sysfs links on the tablet. Only emit known boolean fields, even on mismatch.
# A registered character device alone cannot identify the actual bound platform driver.
LABELS = r"""
set -eu
tree=/sys/firmware/devicetree/base/soc
tty=/sys/class/tty/ttyHS0
same_device() {
    test -c "$1" && test -r "$2/dev" || return 1
    id=$(cat "$2/dev") || return 1
    echo "$id" | grep -Eq '^[0-9]+:[0-9]+$' || return 1
    key=$(printf '%x:%x' "${id%:*}" "${id#*:}") || return 1
    test "$(stat -c '%t:%T' "$1")" = "$key" || return 1
    points_to "/sys/dev/char/$id" "$2"
}
flag() {
    key_name=$1
    shift
    if "$@"; then echo "$key_name=1"; else echo "$key_name=0"; fi
}
points_to() {
    test -d "$1" && test -d "$2" || return 1
    actual=$(readlink -f "$1") || return 1
    expected=$(readlink -f "$2") || return 1
    test -n "$actual" && test "$actual" = "$expected"
}
flag tty_char same_device /dev/ttyHS0 "$tty"
flag tty_se7 points_to "$tty/device/of_node" "$tree/qcom,qup_uart@99c000"
flag tty_geni points_to "$tty/device/driver" /sys/bus/platform/drivers/msm_geni_serial
flag power_char same_device /dev/btpower /sys/class/bt-dev/btpower
n=0
for bt in /sys/bus/platform/drivers/bt_power/*; do
    if points_to "$bt/of_node" "$tree/bt_wcn6750"; then n=$((n+1)); fi
done
flag power_bound test "$n" = 1
"""
FIELDS = ('tty_char', 'tty_se7', 'tty_geni', 'power_char', 'power_bound')


def read_live():
    result = DT['compare_live'](stock(), LABELS, '(' + '|'.join(FIELDS) + ')=[01]')
    labels = result.pop('labels')
    if set(labels) != set(FIELDS):
        raise RuntimeError('Incomplete controller binding response')
    flags = {k: labels[k] == '1' for k in FIELDS}
    result.update(registration=flags,
                  recovery_uart_confirmed=not result['different'] and
                      all(flags[k] for k in ('tty_char', 'tty_se7', 'tty_geni')),
                  hci_transport_verified=False)
    return result


if __name__ == '__main__':
    if not __debug__:
        raise SystemExit('Assertions required')
    result = read_live()
    print(json.dumps(result, indent=2))
    if result['different']:
        raise SystemExit('Recovery DT mismatch')
