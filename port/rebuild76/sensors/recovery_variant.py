"""Select the stock LPASS firmware name from its dedicated read-only DT cell."""
from datetime import datetime, timezone
import json
import sys

from recovery_adsp import GUARD, Recovery
from recovery_dt import compare_live, stock_fields
from sensor_board import report

PROVIDER = '/soc/qfprom@780000'
CELL = PROVIDER + '/adsp_variant@6020'
LOADER = '/soc/qcom,msm-adsp-loader'
PIL = '/soc/qcom,lpass@3700000'
PROPERTIES = {
    PROVIDER: 'compatible reg read-only',
    CELL: 'reg bits phandle',
    LOADER: 'compatible status nvmem-cell-names nvmem-cells adsp-fw-bit-values adsp-fw-names',
    PIL: 'qcom,firmware-name qcom,pas-id',
}

# The provider exposes this one cell separately. The kernel has already
# shifted and masked it. Never open the provider's raw file or a device node.
# Only the firmware name from the stock lookup leaves the tablet.
SELECT = r"""
count=0
for p in /sys/bus/nvmem/devices/qfprom*; do
    test -f "$p/adsp_variant" || continue
    count=$((count+1))
    cell=$p/adsp_variant
    test "$(readlink -f "$p/of_node")" = /sys/firmware/devicetree/base/soc/qfprom@780000
    test ! -L "$cell"
    test "$(stat -c '%s:%a' "$cell")" = 1:444
done
test "$count" = 1
set -- $(od -An -N1 -tu1 "$cell")
test "$#" = 1
case "$1" in
    4) fw=adsp2 ;;
    [0-9]|1[0-5]) fw=adsp ;;
    *) exit 2 ;;
esac
test -f "$fw.mdt"
test "$(readlink -f "$fw.mdt")" = "$mnt/image/$fw.mdt"
test "$(stat -c %d "$fw.mdt")" = "$(stat -c %d .)"
echo "$fw"
"""


def read_live():
    names = report()['adsp']['firmware']
    expected = stock_fields(PROPERTIES)
    if (names != dict(default='adsp', variant_4='adsp2', selected=None)
            or expected[PROVIDER+'/compatible'] != b'qcom,qfprom\0'
            or expected[PROVIDER+'/read-only'] or expected[LOADER+'/status'] not in (b'ok\0', b'okay\0')
            or expected[LOADER+'/nvmem-cells'] != expected[CELL+'/phandle']):
        raise ValueError('Unknown variant selection')
    device = Recovery()
    device.check()
    match = compare_live(expected, 'echo ready=1', r'ready=1')
    if match['different'] or match['labels'] != dict(ready='1'):
        raise ValueError('Different live device tree')
    device.check()
    name = device.shell(GUARD.replace('BOOT_ID', device.boot) + SELECT)
    device.check()
    if name not in ('adsp', 'adsp2'):
        raise ValueError('No matching firmware')
    return dict(utc=datetime.now(timezone.utc).isoformat(), matching_properties=len(expected),
                overlays=3, dedicated_cell=True, selected=name, selected_mdt_present=True,
                active_firmware_confirmed=False, load_attempted=False)


if __name__ == '__main__':
    if not __debug__ or sys.argv[1:]:
        raise SystemExit('Requires assertions and no options')
    try:
        print(json.dumps(read_live(), indent=2))
    except Exception as exc:
        raise SystemExit('Firmware selection unavailable (' + type(exc).__name__ + ')') from None
