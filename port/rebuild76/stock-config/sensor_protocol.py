"""Report only the stock wire layout of selected SSC messages and init dependencies."""
import re

FILES = {
    'etc/init/init.vendor.sensors.rc': 'init',
    'etc/init/vendor.sensors.sscrpcd.rc': 'init',
    'etc/sensors/sns_reg_config': 'registry_setup',
    **{f'etc/sensors/proto/sns_{name}.proto': 'schema'
       for name in ('suid', 'std', 'std_type', 'std_sensor', 'registry', 'client')},
}

MESSAGES = {
    'sns_suid_req': 'data_type register_updates default_only',
    'sns_suid_event': 'data_type suid',
    'sns_client_request_msg': 'suid msg_id susp_config request',
    'suspend_config': 'client_proc_type delivery_type',
    'sns_client_event_msg': 'suid events',
    'sns_client_event': 'msg_id timestamp payload',
    'sns_std_request': 'payload',
    'sns_std_attr_req': 'register_updates',
    'sns_std_attr_event': 'attributes',
    'sns_std_attr': 'attr_id value',
    'sns_std_attr_value': 'values',
    'data': 'subtype str flt sint boolean',
    'sns_std_suid': 'suid_low suid_high',
    'sns_registry_read_req': 'name',
    'sns_registry_read_event': 'name data',
}
TYPES = set(MESSAGES) | set('string fixed64 sfixed64 uint64 bool float int32 uint32 sint32 sint64 '
                            'fixed32 bytes sns_registry_data sns_std_client_processor '
                            'sns_client_delivery'.split())
ENUMS = {
    'SNS_SUID_MSGID_SNS_SUID_': 'REQ EVENT DISCOVERY_DONE_EVENT',
    'SNS_STD_MSGID_SNS_STD_': 'ATTR_REQ ATTR_EVENT ERROR_EVENT',
    'SNS_STD_SENSOR_ATTRID_': 'NAME TYPE AVAILABLE VERSION STREAM_TYPE PHYSICAL_SENSOR DYNAMIC',
    'SNS_REGISTRY_MSGID_SNS_REGISTRY_': 'READ_REQ READ_EVENT',
    'SNS_STD_CLIENT_PROCESSOR_': 'APSS',
    'SNS_CLIENT_DELIVERY_': 'WAKEUP',
}


def select_protocol(path):
    return FILES.get(path)


def declarations(text):
    # Suppress comments and quoted literals (including default strings).
    text = re.sub(r'//[^\n]*|/\*.*?\*/|"(?:[^"\\]|\\.)*"', ' ', text, flags=re.S)
    enum = {}
    for prefix, keys in ENUMS.items():
        for key in keys.split():
            name = prefix + key
            found = re.findall(r'\b' + name + r'\s*=\s*(\d{1,5})\s*;', text)
            if len(found) == 1:
                enum[name] = int(found[0])
    stack, fields = [], {}
    token = re.compile(r'\bmessage\s+(\w+)\s*\{|[{}]|'
                       r'\b(?:(optional|required|repeated)\s+)?(\w+)\s+(\w+)\s*=\s*(\d{1,4})\b')
    for match in token.finditer(text):
        name, rule, typ, key, index = match.groups()
        if name or match[0] == '{':
            stack.append(name)
        elif match[0] == '}':
            if not stack:
                raise ValueError('Unexpected message end')
            stack.pop()
        else:
            parent = next((n for n in reversed(stack) if n), None)
            if parent in MESSAGES and key in MESSAGES[parent].split() and typ in TYPES:
                values = fields.setdefault(parent, {})
                if key in values:
                    raise ValueError('Ambiguous wire layout')
                values[key] = [rule or 'member', typ, int(index)]
    if stack:
        raise ValueError('Unterminated message')
    return dict(constants=enum, fields=fields)


TOKENS = {
    'vendor_tree': '/vendor/etc/sensors', 'vendor_data': '/data/vendor/sensors',
    'persistent': '/persist', 'persist_mount': '/mnt/vendor/persist',
    'config': 'sns_reg_config', 'version': 'sns_reg_version', 'root': 'sensors_registry',
    'sensor_files': '/sensors/', 'registry': 'registry', 'json': '.json', 'list': 'json.lst',
    'dsp': 'adsp', 'slpi': 'slpi', 'domain': 'sensorspd', 'daemon': 'sscrpcd',
    'ssc': 'ssc', 'rpc': 'adsprpc', 'property': 'property:', 'enabled': 'enabled',
    'soc': 'soc_id', 'platform': 'hw_platform', 'platform_subtype': 'platform_subtype',
    'sys': '/sys/', 'read_only': 'ro.', 'versioned': 'version',
    'late_start': 'late_start', 'boot': 'boot', 'post_fs': 'post-fs',
    'firmware': '/firmware', 'dsp_device': 'dev/adsprpc', 'sensors': 'sensors',
}
ACTIONS = set('on start stop restart service disabled oneshot class group user chown chmod '
              'mkdir write copy rm rmdir symlink restorecon_recursive restorecon wait '
              'setprop exec exec_start trigger import'.split())


def protocol_report(kind, data):
    if not data or b'\x00' in data:
        raise ValueError('Only static text is supported')
    text = data.decode('utf-8')
    if kind == 'schema':
        return declarations(text)
    if kind not in ('init', 'registry_setup'):
        raise ValueError('Unexpected sensor input')
    actions = []
    for line in text.splitlines():
        line = line.split('#', 1)[0].split('//', 1)[0].strip().lower()
        if not line:
            continue
        command = line.split()[0]
        keys = [k for k, marker in TOKENS.items() if marker in line]
        actions.append(dict(operation=command if command in ACTIONS else 'other', markers=keys))
        if len(actions) > 512:
            raise ValueError('Too many init actions')
    return dict(actions=actions)
