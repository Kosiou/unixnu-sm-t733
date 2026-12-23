"""Decode only structural settings relevant to T733 audio and Bluetooth bring-up."""
import re
import struct
import xml.etree.ElementTree as ET

# No address files, NVM files, amplifier coefficients, ACDB, persist, logs,
# firmware contents or device nodes.
MIXER = re.compile(r'etc/(?:audio/)?mixer_paths(?:[._-][a-zA-Z0-9_-]{1,72})?\.xml')
PLATFORM = re.compile(r'etc/(?:audio/)?audio_platform_info(?:[._-][a-zA-Z0-9_-]{1,72})?\.xml')
POLICY = re.compile(r'etc/(?:audio/)?audio_policy_configuration(?:[._-][a-zA-Z0-9_-]{1,72})?\.xml')
BT_RC = re.compile(r'etc/init/(?:android\.hardware\.bluetooth|vendor\.qti\.hardware\.bluetooth|'
                   r'init\.(?:vendor\.)?(?:qcom\.)?(?:bt|bluetooth))[a-zA-Z0-9_@.\-]{0,72}\.rc')
BT_CONFIG = {'etc/bluetooth/bt_vendor.conf', 'etc/bluetooth/bt_stack.conf'}
# Limit HAL reads to the Bluetooth implementation, vendor adapter and service.
# A matched basename alone is not proof that an Android service loaded the file.
BT_HAL = re.compile(
    r'(?:(?:lib|lib64)/(?:libbt-vendor(?:[-_]qti)?|hw/(?:android|vendor\.qti)\.hardware\.'
    r'bluetooth@1\.[01]-impl(?:-qti)?)\.so|bin/hw/(?:android|vendor\.qti)\.hardware\.'
    r'bluetooth@1\.[01]-service(?:-qti)?)')
BT_PATCH = re.compile(r'firmware/(?:(?:bluetooth|qca)/)?msbtfw[0-9a-fA-F]{2}\.(?:mbn|tlv)')
# For the remaining libraries, modules and firmware only list directory entries.
NAMES = re.compile(
    r'(?:lib(?:64)?/hw/(?:bluetooth|audio\.primary|audio\.bluetooth)[a-zA-Z0-9_@.\-]{0,72}\.so'
    r'|etc/vintf/manifest/[a-zA-Z0-9_@.\-]{0,50}bluetooth[a-zA-Z0-9_@.\-]{0,50}\.xml'
    r'|lib/modules/(?:adsp[-_]loader|q6[-_]notifier|btpower|msm[-_]geni[-_]serial|'
    r'i2c[-_]msm[-_]geni|cs35l45[-_]i2c|snd[-_]soc[-_]cs35l45(?:[-_]i2c)?|'
    r'snd[-_]soc[-_]cirrus[-_]amp|snd[-_]soc[-_]lahaina)\.ko'
    r'|firmware/(?:adsp2?\.mdt|cs35l45[a-zA-Z0-9_.\-]{0,50}\.wmfw))')
RATES = {'KHZ_8': 8000, 'KHZ_11P025': 11025, 'KHZ_16': 16000, 'KHZ_22P05': 22050,
         'KHZ_32': 32000, 'KHZ_44P1': 44100, 'KHZ_48': 48000, 'KHZ_88P2': 88200,
         'KHZ_96': 96000, 'KHZ_176P4': 176400, 'KHZ_192': 192000,
         'KHZ_352P8': 352800, 'KHZ_384': 384000}
NUMBERS = {s: n for n, s in enumerate((
    'One Two Three Four Five Six Seven Eight Nine Ten Eleven Twelve Thirteen Fourteen Fifteen '
    'Sixteen Seventeen Eighteen Nineteen Twenty TwentyOne TwentyTwo TwentyThree TwentyFour '
    'TwentyFive TwentySix TwentySeven TwentyEight TwentyNine Thirty ThirtyOne ThirtyTwo'
).split(), 1)}
CONTROLS = {
    'QUAT_TDM SlotNumber': {k: v for k, v in NUMBERS.items() if v in (1, 2, 4, 8, 16, 32)},
    'QUAT_TDM SlotWidth': {str(v): v for v in (16, 24, 32)},
}
for direction in ('RX', 'TX'):
    prefix = f'QUAT_TDM_{direction}_0 '
    CONTROLS[prefix + 'SampleRate'] = RATES
    CONTROLS[prefix + 'Channels'] = NUMBERS
    CONTROLS[prefix + 'Format'] = {v: v for v in ('S16_LE', 'S24_LE', 'S32_LE')}
for side in ('Left', 'Right'):
    for line in ('ASPRX1', 'ASPRX2', 'ASPTX1', 'ASPTX2', 'ASPTX3', 'ASPTX4'):
        CONTROLS[f'{side} {line} Slot Position'] = {str(v): v for v in range(64)}


def select(path):
    if '..' in path or re.search(r'(?:calib|acdb|coeff|nvram|persist)', path, re.I):
        return None
    for pattern, kind in ((MIXER, 'mixer'), (PLATFORM, 'platform'), (POLICY, 'policy'),
                          (BT_RC, 'bluetooth'), (BT_HAL, 'bt_hal'), (BT_PATCH, 'listed'),
                          (NAMES, 'listed')):
        if pattern.fullmatch(path):
            return kind
    if path in BT_CONFIG:
        return 'bluetooth'
    return None


def mixer_controls(tree):
    # Keep distinct paths separate. An inactive profile and the factory defaults
    # must never be combined to infer a runtime bit clock.
    profiles = []
    for index, node in enumerate([tree, *tree.iter('path')]):
        values, unknown = {}, set()
        for ctl in node.findall('ctl'):
            key = ctl.get('name')
            if key not in CONTROLS:
                continue
            actual = CONTROLS[key].get(ctl.get('value', '').strip())
            if actual is None or (key in values and values[key] != actual):
                unknown.add(key)
            else:
                values[key] = actual
        if not values and not unknown:
            continue
        for key in unknown:
            values.pop(key, None)
        attrs = dict(profile=index, defaults=index == 0,
                     speaker_hint=bool(re.search('speaker|spk', node.get('name', ''), re.I)),
                     values=values, unresolved=sorted(unknown))
        for side in ('RX', 'TX'):
            rate = values.get(f'QUAT_TDM_{side}_0 SampleRate')
            slots = values.get('QUAT_TDM SlotNumber')
            width = values.get('QUAT_TDM SlotWidth')
            if rate and slots and width:
                attrs[side.lower() + '_calculated_hz'] = rate * slots * width
        profiles.append(attrs)
    return dict(profiles=profiles, path_selection_verified=False)


def bt_literals(data):
    return dict(ttyHS0=bool(re.search(rb'/dev/ttyHS0\b', data)),
                btpower=bool(re.search(rb'/dev/btpower\b', data)),
                wcn6750=bool(re.search(rb'\bwcn6750\b', data, re.I)),
                uart=bool(re.search(rb'\buart\b', data, re.I)),
                msbtfw=b'msbtfw' in data.lower(),
                ttyHS_template=bool(re.search(rb'/dev/ttyHS%[du]', data)),
                crtscts_literal=b'CRTSCTS' in data)


def transport_literals(data):
    """Fixed code indicators only. No path expansion or property reads."""
    d = data.lower()
    return dict(
        efs_bluetooth=b'/efs/bluetooth/' in d,
        efs_bt_addr=b'/efs/bluetooth/bt_addr' in d,
        factory_file_property=b'ro.bt.bdaddr_path' in d,
        boot_address_property=b'ro.boot.btmacaddr' in d,
        factory_address_property=bool(re.search(rb'ro\.(?:boot\.btmac|bluetooth\.bdaddr)\b', d)),
        persist_address_property=b'persist.service.bdroid.bdaddr' in d or
                                 b'persist.vendor.service.bdroid.bdaddr' in d,
        bt_nv_library=b'libbtnv.so' in d or b'libbtnv_vendor.so' in d,
        bt_nv_api=b'bt_nv_cmd' in d,
        nv_item=b'nv_bd_addr' in d,
        nvm_tag=b'nvm_tag' in d or b'nvm tag' in d,
        controller_address=b'read_bd_addr' in d or b'read bd addr' in d,
        hci_ibs=b'ibs_wake' in d or b'ibs_wcn' in d or b'ibshandler' in d,
        modem_control=b'tiocm' in d,
        baud_115200=bool(re.search(rb'(?<![0-9])115200(?![0-9])', d)),
        baud_3000000=bool(re.search(rb'(?<![0-9])3000000(?![0-9])', d)),
        baud_3200000=bool(re.search(rb'(?<![0-9])3200000(?![0-9])', d)),
        baud_4000000=bool(re.search(rb'(?<![0-9])4000000(?![0-9])', d)),
        vendor_uart=b'/dev/ttyhs0' in d,
    )


def bt_hal(payload, *, transport=False):
    return readonly_elf(payload, transport_literals if transport else bt_literals)


def readonly_elf(payload, match):
    """Return only allowlisted indicators in read-only, non-executable ELF segments."""
    if len(payload) < 64 or payload[:4] != b'\x7fELF' or payload[5:7] != b'\x01\x01':
        return dict(skipped='unsupported_elf')
    bits = {1: 32, 2: 64}.get(payload[4])
    kind, machine, version = struct.unpack_from('<HHI', payload, 16)
    if (bits, machine) not in ((32, 40), (64, 183)) or kind not in (2, 3) or version != 1:
        return dict(skipped='unsupported_elf')
    if bits == 32:
        start, = struct.unpack_from('<I', payload, 28)
        header, step, count = struct.unpack_from('<HHH', payload, 40)
    else:
        start, = struct.unpack_from('<Q', payload, 32)
        header, step, count = struct.unpack_from('<HHH', payload, 52)
    if ((header, step) != ((52, 32) if bits == 32 else (64, 56)) or
            start < header or not 1 <= count <= 128 or start + step * count > len(payload)):
        return dict(skipped='invalid_headers')
    result = {}
    segments = 0
    for pos in range(start, start + step * count, step):
        if bits == 32:
            ptype, offset, _, _, size, memory, flags, _ = struct.unpack_from('<8I', payload, pos)
        else:
            ptype, flags, offset, _, _, size, memory, _ = struct.unpack_from('<II6Q', payload, pos)
        if ptype != 1 or flags & 7 != 4 or not size:
            continue
        if size > memory or offset + size > len(payload):
            return dict(skipped='invalid_segment')
        segments += 1
        for key, value in match(payload[offset:offset + size]).items():
            result[key] = result.get(key, False) or value
    if not segments:
        return dict(skipped='no_read_only_segment')
    return dict(bits=bits, segments=segments, literals=result, active_transport_verified=False)


def describe(kind, payload):
    if kind == 'bt_hal':
        return bt_hal(payload)
    if kind == 'bluetooth':
        # Ignore commented lines and never store arbitrary text or property values.
        tokens = b'\n'.join(line.split(b'#', 1)[0] for line in payload.splitlines())
        return bt_literals(tokens)
    if b'<!DOCTYPE' in payload.upper() or b'<!ENTITY' in payload.upper() or b'\0' in payload:
        return dict(skipped='unsupported_xml')
    try:
        tree = ET.fromstring(payload)
    except (ET.ParseError, ValueError, LookupError):
        return dict(skipped='xml_parse_error')
    if kind == 'mixer':
        return mixer_controls(tree)
    return dict(speaker_path=any(b in payload for b in (b'SND_DEVICE_OUT_SPEAKER', b'AUDIO_DEVICE_OUT_SPEAKER')),
                quat_rx=bool(re.search(rb'QUAT[_-]TDM[_-]RX', payload, re.I)),
                quat_tx=bool(re.search(rb'QUAT[_-]TDM[_-]TX', payload, re.I)),
                has_cs35l45=b'cs35l45' in payload.lower())
