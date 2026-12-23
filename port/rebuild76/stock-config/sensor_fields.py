"""Fixed sensor boot and registry indicators in the stock vendor image."""
from fields import readonly_elf
import re


def select_sensor(path):
    if path in ('etc/init/init.vendor.sensors.rc', 'etc/init/vendor.sensors.sscrpcd.rc',
                'etc/init/vendor.qti.adsprpc-guestos-service.rc', 'etc/sensors/sns_reg_config'):
        return 'configuration'
    if path in ('etc/sensors/hals.conf', 'etc/sensors/sns_reg_version', 'etc/sensors/sensors_registry',
                'etc/sensors/config', 'etc/sensors/proto', 'etc/sensors/json.lst'):
        return 'listed'
    if re.fullmatch(r'etc/sensors/proto/sns_(?:client|suid|std|registry|std_type|std_sensor|'
                    r'accel|gyro|mag|ambient_light)\.proto', path):
        return 'schema'
    if re.fullmatch(r'(?:bin/(?:hw/)?(?:sscrpcd|sensors\.qti|adsprpcd)|'
                    r'lib(?:64)?/(?:libsensorslog|libsnsapi|libssc|libsns_registry|libadsprpc|'
                    r'libsensorsconfig|libsensorslogutils)\.so)', path):
        return 'service'
    return None


def indicators(data):
    markers = {
        'sensor_configuration': b'/vendor/etc/sensors/',
        'sensor_service': b'sensors.qti',
        'rpc_service': b'sscrpcd',
        'rpc_library': b'libadsprpc',
        'rpc_open': b'remote_handle_open',
        'sensor_domain': b'sensorspd',
        'sensor_attach': b'attachsensorspd',
        'lpass': b'adsp',
        'slpi': b'slpi',
        'registry': b'registry',
        'registry_config': b'sns_reg_config',
        'registry_version': b'sns_reg_version',
        'registry_root': b'sensors_registry',
        'registry_list': b'json.lst',
        'apps_files': b'apps_std',
        'rpc_files': b'fastrpc_shell',
        'sensor_proto': b'sns_suid',
        'registry_client': b'sns_registry',
        'default_only': b'default_only',
        'register_updates': b'register_updates',
        'discovery_done': b'suid_discovery_done',
        'client_tech': b'client_tech',
        'has_json': b'.json',
        'hal_service': b'sensors.ssc',
    }
    lower = data.lower()
    return {key: token in lower for key, token in markers.items()}


def sensor_report(kind, data):
    if kind == 'service':
        return readonly_elf(data, indicators)
    if kind not in ('configuration', 'schema'):
        raise ValueError('Unexpected sensor item')
    lines = [line.split(b'#', 1)[0].split(b'//', 1)[0].strip() for line in data.splitlines()]
    selected = b'\n'.join(line for line in lines if line)
    report = dict(literals=indicators(selected))
    if kind == 'configuration':
        report['services'] = sum(line.startswith(b'service ') for line in lines)
        report['disabled'] = sum(line == b'disabled' for line in lines)
    else:
        report['message_count'] = sum(line.startswith(b'message ') for line in lines)
        report['lookup_512'] = bool(re.search(rb'\bSNS_SUID_MSGID_SNS_SUID_REQ\s*=\s*512\b', selected))
        report['report_768'] = bool(re.search(rb'\bSNS_SUID_MSGID_SNS_SUID_EVENT\s*=\s*768\b', selected))
    return report
