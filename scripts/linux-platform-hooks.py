"""Resolve absent optional weak imports to null in the offline Linux bindings build."""
from pathlib import Path
import re
p = Path('.cache/xnu-work/bsd/dev/native_usb_debug.c')
text = p.read_text()
names = set("""native_adreno_gpu_profile_dump native_adreno_gpu_profile_start
native_adreno_gpu_profile_stop native_adreno_metal_dump_stats native_boot_log_panic
native_ram_block_dump_stats native_usb_net_dump_stats native_usb_net_receive
native_usb_net_set_link native_usb_net_start t733_cpu_power_dump_stats
t733_display_dump t733_pmic_keys_dump t733_tlmm_dump_stats""".split())
for name in sorted(names):
    marker = f'#define {name} ((__typeof__(&{name}))0)'
    if marker in text:
        continue
    decl = re.search(r'extern [^;\n]+\b'+name+r'\([^;\n]*weak_import[^;\n]*;', text)
    if not decl:
        raise ValueError(name)
    text = text[:decl.end()] + '\n' + marker + text[decl.end():]
if text != p.read_text():
    tmp = p.with_suffix('.linux.tmp')
    tmp.write_text(text)
    tmp.replace(p)
