"""Compile the local W9021 input archive from an existing T733 kernel recipe."""
import argparse
import json
import os
from pathlib import Path
import runpy
import subprocess as sp
import sys
from types import SimpleNamespace

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]


def build(tree, output):
    tree = tree.resolve(strict=True)
    output = output.resolve()
    output.mkdir(parents=True, mode=0o700, exist_ok=False)
    compile_source = runpy.run_path(str(ROOT / "device/scripts/build-touch-input.py"))["compile_source"]
    recipe = tree / "build/xnu/ios-obj/DEVELOPMENT_ARM64_BCM2837/iokit/DEVELOPMENT/IOPlatformExpert.cpo.json"
    record = json.loads(recipe.read_text().strip().rstrip(","))
    include = [HERE, ROOT / "device/package", ROOT / "device/drivers/NativeGeniI2c",
               tree / ".cache/xnu-work/osfmk"]
    objects = []
    for stem in ("W9021", "T733PenReport", "T733PenHid", "T733Pen"):
        obj = output / (stem + ".o")
        compile_source(record, HERE / (stem + ".cpp"), obj, include, output)
        if stem == "T733PenHid":
            # The original HID family becomes available after IOBSD. The
            # touch archive supplies the IOHIDDevice ABI bindings at link time.
            late = output / "T733PenHid.late.o"
            sp.run(["llvm-objcopy", "--remove-section=__DATA,__mod_init_func",
                    "--globalize-symbol=__GLOBAL__sub_I_T733PenHid.cpp", obj, late], check=True)
            obj = late
        objects.append(obj)
    archive = output / "libT733Pen.a"
    sp.run(["llvm-ar", "rcs", archive, *objects], check=True)
    return archive


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("tree", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    sys.path.insert(0, str(ROOT / "core/scripts"))
    from unixnu.kernel import linux_env
    os.environ.update(linux_env(SimpleNamespace(tree=args.tree.resolve(strict=True))))
    print(build(args.tree, args.output))
