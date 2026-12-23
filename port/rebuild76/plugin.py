from pathlib import Path
from signcheck import check
import sys
root=Path('core').resolve()
src=root/'scripts/build-adreno-metal-plugin.py'
text=src.read_text()
text=text[:text.index("subprocess.run(['codesign'")]+text[text.index("(bundle / 'Info.plist').write_bytes"):text.index("subprocess.run(['codesign'",text.index("(bundle / 'Info.plist').write_bytes"))]
text=text.replace("subprocess.run(['python3', ROOT / 'scripts/build-adreno-metal-bridge.py', '--target', args.target], check=True)","")
text=text.replace("'-Werror',","'-Werror','-Wno-error=unused-but-set-global',")
text=text.replace('build/adreno-metal-plugin\')', 'build/adreno-metal-plugin76\')')
sys.argv=[str(src),'--skip-shader-validation','--gpu-abi-dir',str(Path('device/drivers/Adreno6xx').resolve()),'--scanout-copy','off','--quartzcore-display-state','off','--single-sample','off','--turnip-replay','off','--turnip-debug','','--turnip-smoke-debug','','--shader-compiler',str(root/'.cache/mesa-tools/bin/glslangValidator')]
__file__=str(src)
exec(compile(text,str(src),'exec'))
subprocess.run(['rcodesign','sign','--binary-identifier','libvulkan_freedreno.dylib:org.blu-sharky.turnip',bundle],check=True)
record=dict(cdhash=check(exe),turnip_cdhash=check(turnip_lib))
(OUT/'trust.json').write_text(json.dumps(record))
