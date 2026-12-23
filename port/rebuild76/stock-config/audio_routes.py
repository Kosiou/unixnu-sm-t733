"""Resolve a limited graph of SM-T733 speaker controls from factory XML."""
from collections import Counter
import re
import xml.etree.ElementTree as ET

from fields import CONTROLS, RATES

FILES = {
    'etc/mixer_paths.xml': 'mixer',
    'etc/audio_platform_info.xml': 'platform',
    'etc/audio_platform_info_diff.xml': 'platform',
    'etc/audio_policy_configuration.xml': 'policy',
    'etc/audio_policy_configuration_base.xml': 'policy',
    'etc/audio_policy_configuration_sec.xml': 'policy',
}
TOGGLE = {'On': 1, 'Off': 0, '1': 1, '0': 0}
MUX = {k: k for k in ('Zero', 'ASP_RX1', 'ASP_RX2', 'DSP_TX1', 'DSP_TX2', 'VMON',
                       'IMON', 'ERR_VOL', 'VDD_BATTMON', 'VDD_BSTMON', 'TEMPMON', 'CLASSH_TGT')}
ALLOWED = dict(CONTROLS)
for side in ('Left', 'Right'):
    for name in ('AMP Mute', 'SYNC Enable Switch', 'PLL Force Enable Switch',
                 'DSP1 Boot Switch', 'DSP1 Enable Switch', 'Hibernate Mode'):
        ALLOWED[f'{side} {name}'] = TOGGLE
    ALLOWED[f'{side} Amplifier Mode'] = {k: k for k in ('None', 'SPK', 'RCV')}
    for name in ('DACPCM', *(f'ASP_TX{i}' for i in range(1, 5)), *(f'DSP_RX{i}' for i in range(1, 9))):
        ALLOWED[f'{side} {name} Source'] = MUX
for name in ('AMP0 SPK Switch', 'AMP1 SPK Switch', 'Instance ID Support'):
    ALLOWED[name] = TOGGLE
QUAT = re.compile(r'QUAT[-_ ]TDM[-_ ](RX|TX)(?:[-_ ]0(?!\d)|\b)', re.I)


def select_audio(path):
    return FILES.get(path)


def mixer(tree):
    # Top-level definitions are named only inside this function. Referenced
    # paths are expanded at the point of use, retaining conflicting values.
    paths = list(tree.findall('path'))
    if len(paths) > 4096:
        raise ValueError('excessive mixer paths')
    refs = {}
    for index, item in enumerate(paths, 1):
        if item.get('name'):
            refs.setdefault(item.get('name'), []).append(index)
    rows = [tree, *paths]
    details, summary = [], Counter()
    for index, item in enumerate(rows):
        values, unknown, links, deps = {}, set(), set(), Counter()
        hints = bool(re.search('speaker|spk', item.get('name', ''), re.I))

        def walk(pos, stack):
            if pos in stack or len(stack) >= 16 or deps['visited'] >= 256:
                deps['blocked'] += 1
                return
            deps['visited'] += 1
            for entry in rows[pos]:
                name = entry.get('name', '')
                if entry.tag == 'path' and pos:
                    candidates = refs.get(name, ())
                    if len(candidates) != 1:
                        deps['missing_or_ambiguous'] += 1
                    else:
                        walk(candidates[0], (*stack, pos))
                elif entry.tag == 'ctl':
                    raw = entry.get('value', '').strip()
                    if name in ALLOWED:
                        value = ALLOWED[name].get(raw)
                        if value is None or (name in values and values[name] != value):
                            unknown.add(name)
                        else:
                            values[name] = value
                    else:
                        for match in QUAT.finditer(name + ' ' + raw):
                            if TOGGLE.get(raw, 1):
                                links.add(match[1].upper())
                        if name.startswith(('Left ', 'Right ')):
                            deps['other_side_controls'] += 1

        walk(index, ())
        for key in unknown:
            values.pop(key, None)
        if hints:
            summary['speaker_paths'] += 1
            summary['speaker_paths_with_both_links'] += len(links) == 2
            summary['speaker_paths_with_rx'] += 'RX' in links
            summary['speaker_paths_with_tx'] += 'TX' in links
        if deps['blocked'] or deps['missing_or_ambiguous']:
            summary['incomplete_paths'] += 1
        if not (values or unknown or links or (hints and deps['other_side_controls'])):
            continue
        details.append(dict(index=index, defaults=not index, speaker_hint=hints,
                            route_hints=sorted(links),
                            references=dict(deps), values=values, unresolved=sorted(unknown)))
    return dict(paths=len(paths), summary=dict(summary), profiles=details)


def platform(tree):
    summary = Counter()
    for row in tree.iter():
        keys = ' '.join(row.attrib.values()).upper()
        directions = {m[1].upper() for m in QUAT.finditer(keys)}
        if not directions:
            continue
        role = ('speaker' if 'SND_DEVICE_OUT_SPEAKER' in keys else
                'feedback' if 'SND_DEVICE_IN_VI_FEEDBACK' in keys else 'other')
        for direction in directions:
            summary[role + '_' + direction] += 1
    return dict(links=dict(summary))


def policy(tree):
    # Only primary outputs statically routed to a declared speaker sink.
    formats = {'AUDIO_FORMAT_PCM_16_BIT', 'AUDIO_FORMAT_PCM_24_BIT_PACKED',
               'AUDIO_FORMAT_PCM_8_24_BIT', 'AUDIO_FORMAT_PCM_32_BIT', 'AUDIO_FORMAT_PCM_FLOAT'}
    rows = []
    for mod in tree.iter('module'):
        if mod.get('name') != 'primary':
            continue
        sinks = {item.get('tagName') for item in mod.iter('devicePort')
                 if item.get('type') == 'AUDIO_DEVICE_OUT_SPEAKER' and item.get('role') == 'sink'}
        sources = {name.strip() for route in mod.iter('route') if route.get('sink') in sinks
                   for name in route.get('sources', '').split(',') if name.strip()}
        for port in mod.iter('mixPort'):
            if port.get('role') != 'source' or port.get('name') not in sources:
                continue
            flags = port.get('flags', '')
            for profile in port.findall('profile'):
                fmt = profile.get('format')
                if fmt not in formats:
                    continue
                rates = set(re.findall(r'\b\d{4,6}\b', profile.get('samplingRates', '')))
                rows.append(dict(primary='AUDIO_OUTPUT_FLAG_PRIMARY' in flags, format=fmt,
                                 stereo='AUDIO_CHANNEL_OUT_STEREO' in profile.get('channelMasks', ''),
                                 rates=sorted({hz for hz in RATES.values() if str(hz) in rates})))
    return dict(outputs=rows, includes=sum(node.tag.endswith('}include') for node in tree.iter()))


def audio_report(kind, payload):
    if (b'<!DOCTYPE' in payload.upper() or b'<!ENTITY' in payload.upper() or
            b'\0' in payload or len(payload) > 1 << 20):
        return dict(skipped='unsupported_xml')
    try:
        tree = ET.fromstring(payload)
    except (ET.ParseError, ValueError, LookupError):
        return dict(skipped='xml_parse_error')
    return {'policy': policy, 'platform': platform, 'mixer': mixer}[kind](tree)
