"""USB-owner readback only. No authority to allocate a slot or a bank."""
import re
def check(data):
    prefix=b'T733 WPSS22 '
    rows=re.findall(prefix+rb'([^\r\n\0]*)(?=[\r\n\0])',data)
    if data.count(prefix)!=1 or rows!=[b'usb-routes=0']:
        raise ValueError('Missing, repeated, or failed USB route audit')
    if re.search(rb'T733 WPSS(?!22 )[0-9]+ ',data):
        raise ValueError('Unexpected wireless build output')
    return dict(usb_routes_verified=True)
