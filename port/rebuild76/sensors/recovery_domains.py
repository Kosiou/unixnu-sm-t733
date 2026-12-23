"""Classify the stock ADSP service descriptions on the read-only firmware volume."""
from datetime import datetime, timezone
import json
import re
import subprocess

from recovery_adsp import GUARD, Recovery
from adsp_image import read_private

DOMAINS = ('root_pd', 'audio_pd', 'sensor_pd')
LIST = r"""
for f in adsp*.jsn; do
    test -f "$f" || continue
    test "$(readlink -f "$f")" = "$mnt/image/$f"
    test "$(stat -c %d "$f")" = "$(stat -c %d .)"
    printf '%s %s\n' "$f" "$(stat -c %s "$f")"
done
"""


def names(device, guard):
    files = {}
    for row in device.shell(guard + LIST).splitlines():
        item = re.fullmatch(r'(adsp[a-z_]{0,12}\.jsn) ([1-9][0-9]{0,5})', row)
        if not item or item[1] in files or int(item[2]) > 65536 or len(files) >= 12:
            raise ValueError('unexpected ADSP service metadata')
        files[item[1]] = int(item[2])
    return files


def describe(raw):
    info = json.loads(raw)
    fields = info['sr_domain']
    routes = info['sr_service']
    if not isinstance(routes, list) or len(routes) > 512:
        raise ValueError('unexpected service map')
    if (fields['soc'] != 'msm' or fields['domain'] != 'adsp' or
            fields['subdomain'] not in DOMAINS):
        return None
    instance = fields['qmi_instance_id']
    if type(instance) is not int or not 0 < instance < 65536:
        raise ValueError('unexpected notifier instance')
    registered = sum(row.get('provider') == 'tms' and row.get('service') == 'servreg'
                     for row in routes)
    return fields['subdomain'], dict(instance=instance, services=len(routes), registry=registered)


def report():
    image = read_private()[0]
    literal = {key: ('msm/adsp/' + key + '\0').encode() in image for key in DOMAINS}
    device = Recovery()
    guard = GUARD.replace('BOOT_ID', device.boot)
    device.check()
    files = names(device, guard)
    domains = {}
    other = invalid = 0
    for name, size in files.items():
        device.check()
        cmd = guard + f"""
test "$(readlink -f {name})" = "$mnt/image/{name}"
test "$(stat -c %d {name})" = "$(stat -c %d .)"
test "$(stat -c %s {name})" = {size}
dd if={name} bs={size} count=1 2>/dev/null
"""
        r = subprocess.run(['adb', '-s', device.serial, 'exec-out', cmd],
                           capture_output=True, timeout=12)
        device.check()
        if r.returncode or len(r.stdout) != size:
            raise ValueError('incomplete ADSP service description')
        try:
            result = describe(r.stdout)
        except (ValueError, AttributeError, KeyError, TypeError):
            invalid += 1
            continue
        if result is None:
            other += 1
        elif result[0] in domains:
            raise ValueError('duplicate service description')
        else:
            domains[result[0]] = result[1]
    if files != names(device, guard):
        raise ValueError('changed ADSP service directory')
    device.check()
    return dict(utc=datetime.now(timezone.utc).isoformat(), read_only=True,
                descriptions=len(files), unrecognized=invalid, others=other, domains=domains,
                image_contains=literal, live_state_verified=False)


if __name__ == '__main__':
    try:
        print(json.dumps(report(), indent=2, sort_keys=True))
    except Exception as error:
        raise SystemExit('Service description unavailable: ' + type(error).__name__) from None
