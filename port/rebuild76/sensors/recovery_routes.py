"""Check only the LPASS RPC and audio IOMMU declarations on the paired T733."""
import json
import struct
import sys

from recovery_dt import compare_live, stock_fields

SMMU = '/soc/apps-smmu@15000000'
RPC = '/soc/qcom,msm_fastrpc'
APR = '/soc/qcom,msm-audio-apr'
ION = APR + '/qcom,msm-audio-ion'
CONTEXTS = [RPC + '/qcom,msm_fastrpc_compute_cb' + str(i) for i in (10, 11, 12)]
PROPERTIES = {
    SMMU: 'compatible phandle #iommu-cells qcom,skip-init qcom,use-3-lvl-tables dma-coherent',
    RPC: 'compatible qcom,fastrpc-adsp-audio-pdr qcom,fastrpc-adsp-sensors-pdr',
    APR: 'compatible qcom,subsys-name',
    ION: ('compatible qcom,smmu-version qcom,smmu-enabled iommus '
          'qcom,iommu-dma-addr-pool qcom,smmu-sid-mask'),
}
for node in CONTEXTS:
    PROPERTIES[node] = ('compatible label iommus qcom,iommu-dma-addr-pool '
                        'qcom,iommu-faults dma-coherent-hint-cached')
PROPERTIES[CONTEXTS[-1]] += ' shared-cb'


def describe(properties):
    def cells(node, field, n):
        return struct.unpack('>' + 'I' * n, properties[node + '/' + field])

    phandle, = cells(SMMU, 'phandle', 1)
    if (not phandle or cells(SMMU, '#iommu-cells', 1) != (2,) or
            properties[SMMU + '/compatible'] != b'qcom,qsmmu-v500\0' or
            properties[APR + '/qcom,subsys-name'] != b'apr_adsp\0' or
            cells(ION, 'qcom,smmu-version', 1) != (2,) or
            cells(ION, 'qcom,smmu-sid-mask', 2) != (0, 15)):
        raise ValueError('unrecognized SMMU declaration')
    routes = {}
    for node, sid, name in zip([ION, *CONTEXTS], (0x1801, 0x1803, 0x1804, 0x1805),
                               ('audio', 'rpc10', 'rpc11', 'rpc12')):
        if cells(node, 'iommus', 3) != (phandle, sid, 0):
            raise ValueError('unexpected stream mapping')
        start, size = cells(node, 'qcom,iommu-dma-addr-pool', 2)
        if node == ION:
            if (start, size) != (0x10000000, 0x10000000):
                raise ValueError('unrecognized audio pool')
        elif ((start, size) != (0x80000000, 0x78000000) or
              properties[node + '/label'] != b'adsprpc-smd\0' or
              properties[node + '/qcom,iommu-faults'] != b'stall-disable\0HUPCF\0'):
            raise ValueError('unrecognized ADSP session')
        shared = cells(node, 'shared-cb', 1)[0] if node == CONTEXTS[-1] else 0
        if node == CONTEXTS[-1] and shared != 5:
            raise ValueError('unexpected context sharing')
        routes[name] = dict(stream=sid, selector=sid & 15, shared=shared,
                            pool_mib=size >> 20, mapping_authorized=False)
    return routes


# Check platform bindings by canonical DT node, never by bus enumeration order.
# The driver and group links belong to recovery only. Neither identifies an
# available hardware context bank in the next boot.
LABELS = r"""
set -eu
dt=/sys/firmware/devicetree/base/soc
rpc=$dt/qcom,msm_fastrpc
for index in 10 11 12; do
    n=$rpc/qcom,msm_fastrpc_compute_cb$index
    test -d "$n"
    test ! -e "$n/qcom,secure-context-bank"
    if test "$index" != 12; then test ! -e "$n/shared-cb"; fi
done
echo extras=0
devices=0
drivers=0
groups=0
for p in /sys/bus/platform/devices/*fastrpc* /sys/bus/platform/devices/*audio-ion*; do
    test -L "$p/of_node" || continue
    case "$(readlink -f "$p/of_node")" in
        "$dt/qcom,msm-audio-apr/qcom,msm-audio-ion") bit=1; driver=msm-audio-ion ;;
        "$rpc/qcom,msm_fastrpc_compute_cb10") bit=2; driver=fastrpc ;;
        "$rpc/qcom,msm_fastrpc_compute_cb11") bit=4; driver=fastrpc ;;
        "$rpc/qcom,msm_fastrpc_compute_cb12") bit=8; driver=fastrpc ;;
        *) continue ;;
    esac
    test $((devices & bit)) -eq 0
    devices=$((devices | bit))
    if test -L "$p/driver" && test "$(readlink -f "$p/driver")" = "/sys/bus/platform/drivers/$driver"; then
        drivers=$((drivers | bit))
    fi
    if test -d "$p/iommu_group" && test -L "$p/iommu_group"; then groups=$((groups | bit)); fi
done
echo devices=$devices
echo drivers=$drivers
echo groups=$groups
"""


def report():
    expected = stock_fields(PROPERTIES)
    routes = describe(expected)
    result = compare_live(expected, LABELS, r'(extras|devices|drivers|groups)=([0-9]|1[0-5])')
    labels = result.pop('labels')
    if (result['different'] or labels.get('extras') != '0' or
            set(labels) != {'extras', 'drivers', 'devices', 'groups'}):
        raise ValueError('unexpected live declarations')
    for i, route in enumerate(routes.values()):
        for field in ('devices', 'drivers', 'groups'):
            route[field] = bool(int(labels[field]) & (1 << i))
    return dict(**result, overlays=3, matched_absences=5, routes=routes,
                recovery_only=True, hardware_access=False)


if __name__ == '__main__':
    if sys.argv[1:] or not __debug__:
        raise SystemExit('No options permitted')
    try:
        print(json.dumps(report(), indent=2))
    except Exception as error:
        raise SystemExit('LPASS declarations unavailable: ' + type(error).__name__) from None
