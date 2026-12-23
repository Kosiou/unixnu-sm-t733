"""Supported capture formats and the single active hardware candidate."""
import re


CURRENT = 87
TAG = f'wpss{CURRENT}'


def board_options(version):
    if version < 50:
        return ()
    adc = 1 + (version >= 52) + (version >= 54) + (version >= 55)
    bt = 1 + sum(version >= threshold for threshold in (56, 58, 61, 63, 64, 65, 66, 67, 68, 69))
    adsp = 1 + sum(version >= threshold for threshold in (70, 71, 73, 74, 76, 77, 78, 79, 80, 81, 82, 83, 84, 86, 87))
    options = (('t733-adsp-info',str(adsp)),
               ('t733-adc-info',str(adc)), ('t733-bt-info',str(bt)))
    amp = 1 + (version >= 86) + (version >= 87)
    return options + ((('t733-amp-info',str(amp)),) if version >= 85 else ())


def bridge_name(tag):
    if tag != TAG and not re.fullmatch(r'stack-board-[0-9]{2}', tag):
        raise ValueError('Expected the active candidate or a kernel-only build')
    return f'ath11k-bridge-{tag}'


BRIDGE = bridge_name(TAG)
PREVIOUS = 'wpss86'
RADIO = range(30, CURRENT + 1)
TAGS = tuple(f'wpss{n}' for n in range(20, CURRENT + 1))
SYSTEM_PATCH = 'native-t733-systemos-shutdown.patch'
SWAP_PATCH = 'native-t733-defer-swap-until-data.patch'
WLAN_PATCH = 'native-t733-wlan-discovery.patch'
