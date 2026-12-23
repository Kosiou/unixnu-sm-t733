#!/usr/bin/env python3
"""SM-T733 host helper. Read-only unless --reboot-system is explicitly given."""
import argparse
from contextlib import ExitStack
import fcntl
import hashlib
from pathlib import Path
import re
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parent
ART = ROOT / "artifacts/twrp-t733-usb-12-2"
USB = Path("/sys/bus/usb/devices")
BOOT_ID = "cat /proc/sys/kernel/random/boot_id"
import runpy
pairing = runpy.run_path(str(ROOT / 'pairing.py'))
pin = pairing['pin']
MENU_V1 = pin("menu_v1")
MENU_V2 = pin("menu_v2")
MENU_LAST = pin("menu_last")
MENU_DIAG = pin("menu_diag")
# The kernel assigns extended block minors during discovery. Derive the
# decimal mountinfo keys from the actual block nodes on this boot. The
# one-shot installer embeds this same check before the single write.
UNMOUNTED = r"""
block_key() {
    node="$1"
    sys="/sys/class/block/$node"
    test -b "/dev/block/$node" || return 1
    devno=$(cat "$sys/dev") || return 1
    echo "$devno" | grep -Eq '^[0-9]+:[0-9]+$' || return 1
    real=$(readlink -f "$sys") || return 1
    test "$(readlink -f "/sys/dev/block/$devno")" = "$real" || return 1
    hex=$(printf '%x:%x' "${devno%:*}" "${devno#*:}") || return 1
    test "$(stat -c '%t:%T' "/dev/block/$node")" = "$hex" || return 1
    echo "$devno"
}
unmounted() {
    raw=/sys/class/block/sda34
    test "$(readlink -f /dev/block/by-name/userdata)" = /dev/block/sda34 || return 1
    grep -qx 'PARTNAME=userdata' "$raw/uevent" || return 1
    test "$(cat "$raw/start")" = 19531776 || return 1
    test "$(cat "$raw/size")" = 229267416 || return 1
    rawkey=$(block_key sda34) || return 1
    holder=$(ls -A "$raw/holders") || return 1
    mapped=none
    if test -n "$holder"; then
        test "$holder" = dm-4 || return 1
        h="$raw/holders/$holder"
        test "$(cat "$h/dm/name")" = userdata || return 1
        test "$(ls -A "$h/slaves")" = sda34 || return 1
        extra=$(ls -A "$h/holders") || return 1
        test -z "$extra" || return 1
        mapped=$(block_key "$holder") || return 1
        test "$mapped" != "$rawkey" || return 1
    fi
    for info in /proc/1/mountinfo /proc/self/mountinfo; do
        test -r "$info" || return 1
        awk -v raw="$rawkey" -v mapped="$mapped" '
          NF < 10 || $3 == raw || $3 == mapped || $5 ~ /^\/(data|sdcard)(\/|$)/ {bad=1}
          END {exit (!NR || bad)}
        ' "$info" || return 1
    done
    test "$(cat "$raw/dev")" = "$rawkey" || return 1
    current=$(ls -A "$raw/holders") || return 1
    test "$current" = "$holder" || return 1
    if test -n "$holder"; then
        test "$(cat "$h/dev")" = "$mapped" || return 1
    fi
    return 0
}
"""

# Check again in the same shell that will request the reboot.
CHECK = r"""
set -eu
stop() { echo "STOP $1"; exit 2; }
test "$(cat /proc/sys/kernel/random/boot_id)" = "@BOOT@" || stop boot_id
test "$(id -u)" = 0 || stop uid
test "$(getprop ro.bootloader)" = T733XXS9DYF1 || stop bootloader
test "$(getprop ro.twrp.version)" = 3.7.1_12-2 || stop recovery_version
test -x /system/bin/setprop || stop setprop
test "$(readlink -f /dev/block/by-name/boot)" = /dev/block/sda19 || stop boot
test "$(readlink -f /dev/block/by-name/recovery)" = /dev/block/sda20 || stop recovery
test "$(readlink -f /dev/block/by-name/misc)" = /dev/block/sda10 || stop misc
check_hash() {
    sum=$(sha256sum "$1") || stop "$1"
    test "${sum%% *}" = "$2" || stop "$1"
}
check_hash /dev/block/sda19 @menu_v1@
check_hash /dev/block/sda20 @recovery@
sum=$(dd if=/dev/block/sda10 bs=32 count=1 2>/dev/null | sha256sum)
test "${sum%% *}" = @misc@ || stop misc_command
grep -q ' /cache ' /proc/self/mountinfo || stop cache
""" + UNMOUNTED + r"""
unmounted || stop userdata_mounted_or_layout
for f in /tmp/t733-menu-write /tmp/openrecoveryscript /cache/recovery/command /cache/recovery/openrecoveryscript; do
    test ! -e "$f" && test ! -L "$f" || stop pending_command
done
for f in /tmp/usbreturn*state; do
    test -e "$f" || continue
    n=${f#/tmp/usbreturn}
    test "$(cat "$f")" = "USBRETURN${n%state}_OK" || stop unfinished_return_write
done
for f in /tmp/wpss*state; do
    test -e "$f" || continue
    n=${f#/tmp/wpss}
    test "$(cat "$f")" = "WPSS${n%state}_OK" || stop unfinished_write
done
page=$(grep 'I:Set page:' /tmp/recovery.log | tail -1)
case "$page" in "I:Set page: 'main2'"|"I:Set page: 'main'") ;; *) stop busy ;; esac
echo READY
"""
for name in ('menu_v1', 'recovery', 'misc'):
    CHECK = CHECK.replace('@' + name + '@', pin(name))
REBOOT = "sync && /system/bin/setprop sys.powerctl reboot,"

def adb(*args, timeout=8):
    result = subprocess.run(["adb", *args], capture_output=True, text=True, timeout=timeout)
    if result.returncode:
        reason = next((s for s in result.stdout.splitlines() if s.startswith("STOP ")), "ADB 请求失败")
        raise RuntimeError(reason)
    return result.stdout.strip()

def target():
    rows = [s.split() for s in adb("devices", "-l").splitlines()[1:] if s.strip()]
    if len(rows) != 1 or rows[0][1:2] != ["recovery"]:
        raise RuntimeError("需唯一一台已授权的 USB recovery")
    serial, _, *attrs = rows[0]
    expected = (ROOT / "inputs/T733XXS9DYF1/device-id.sha256").read_text().strip().partition(" ")[0]
    if expected != pin("device") or hashlib.sha256((serial + "\n").encode()).hexdigest() != expected:
        raise RuntimeError("设备标识不符")
    bus = next((a[4:] for a in attrs if a.startswith("usb:")), "")
    if not re.fullmatch(r"\d+-\d+(?:\.\d+)*", bus):
        raise RuntimeError("未识别本机 USB 端口")
    if bus != pairing["usb_port"]():
        raise RuntimeError("Unexpected USB port")
    port = USB / bus
    if (port / "serial").read_text().strip() != serial or usb_id(port) != "18d1:d001":
        raise RuntimeError("USB 设备不符")
    return serial, port

def usb_id(port):
    try:
        return ":".join((port / key).read_text().strip() for key in ("idVendor", "idProduct"))
    except OSError:
        return ""

def observe(serial, port, original, duration=60):
    detached = False
    deadline = time.monotonic() + duration
    while time.monotonic() < deadline:
        ident = usb_id(port)
        if ident != "18d1:d001" and not detached:
            print("USB recovery 已离线，等待确认去向", flush=True)
            detached = True
        try:
            if ident == "1209:0001" and (port / "serial").read_text().strip() == "T733UEFI001":
                print("MENU_USB 已识别 UEFI 菜单串口，等待独立查询")
                return 0
            if ident == "1209:0001" and (port / "serial").read_text().strip() == "T733DBG001":
                print("SYSTEM_USB 已识别系统诊断串口，未检查桌面")
                return 0
            if ident == "18d1:d001" and adb("-s", serial, "get-state", timeout=2) == "recovery":
                current = adb("-s", serial, "shell", BOOT_ID, timeout=2)
                if current and current != original:
                    print("RECOVERY_RETURN 已重新进入 TWRP，停止")
                    return 4
        except (OSError, RuntimeError, subprocess.TimeoutExpired):
            pass
        time.sleep(1)
    if detached:
        print("UNCONFIRMED 未识别系统串口，需查看屏幕，不能据此判定成功")
        return 3
    print("NO_DISCONNECT 未观察到 USB 断开")
    return 5

def run(reboot, selection=None, original_boot=False, expected_boot=None):
    serial, port = target()
    cmd = ("-s", serial, "shell")
    boot = adb(*cmd, BOOT_ID)
    if not re.fullmatch(r"[0-9a-f]{8}(?:-[0-9a-f]{4}){3}-[0-9a-f]{12}", boot):
        raise RuntimeError("无法核对本次启动")
    check = CHECK.replace("@BOOT@", boot)
    if original_boot:
        check = check.replace(pin("menu_v1"),
                              pin("original_boot"))
    else:
        current = adb(*cmd, "sha256sum /dev/block/sda19", timeout=12).partition(" ")[0]
        if current not in (MENU_V1, MENU_V2, MENU_DIAG, MENU_LAST) or (expected_boot and expected_boot != current):
            raise RuntimeError("BOOT 与指定的菜单镜像不符")
        check = check.replace(MENU_V1, current)
    if adb(*cmd, check, timeout=25) != "READY":
        raise RuntimeError("预检结果不完整")
    print("READY 设备、BOOT、RECOVERY、挂载和待执行命令检查通过", flush=True)
    if not reboot:
        return 0
    print("复查后只请求一次系统重启", flush=True)
    try:
        adb(*cmd, check + REBOOT, timeout=30)
    except (RuntimeError, subprocess.TimeoutExpired) as exc:
        if str(exc).startswith("STOP "):
            raise
        print("ADB 未完整返回，继续观察，不重试", flush=True)
    result = observe(serial, port, boot)
    if result or not selection:
        return result
    if usb_id(port) != "1209:0001" or (port / "serial").read_text().strip() != "T733UEFI001":
        raise RuntimeError("未检测到预期的菜单串口，未发送选项")
    # A TEST selection immediately after first enumeration once returned to
    # UEFI. Give the menu a quiet interval, abort on any observed reconnect.
    if selection in ("stock", "test"):
        number = (port / "devnum").read_text().strip()
        if not number.isdecimal():
            raise RuntimeError("无法识别 UEFI 设备编号")
        print("等待菜单串口稳定 15 秒", flush=True)
        for _ in range(30):
            time.sleep(0.5)
            if (usb_id(port) != "1209:0001" or (port / "devnum").read_text().strip() != number
                    or (port / "serial").read_text().strip() != "T733UEFI001"):
                raise RuntimeError("UEFI 端口发生变化，未发送启动请求")
    # Outside the polling loop: a lost acknowledgement never triggers a retry.
    return subprocess.run([sys.executable, str(ROOT / "t733-menu.py"),
                           "--wait", "8", "--usb-port", port.name, "--boot", selection],
                          timeout=80).returncode

def main():
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument("--reboot-system", action="store_true", help="检查通过后请求一次系统重启，观察 USB 最多约 60 秒")
    parser.add_argument("--boot", choices=("stock", "test"), help="重启到 UEFI 后只发送一次指定的启动请求")
    parser.add_argument("--original-boot", action="store_true", help="仅供恢复旧版无菜单串口的 BOOT 后使用")
    args = parser.parse_args()
    if args.boot and (not args.reboot_system or args.original_boot):
        parser.error("--boot 仅可配合 --reboot-system 和新版 BOOT 使用")
    # Serialize helpers and respect the existing deployment locks if present.
    with ExitStack() as stack:
        for path in [Path(__file__).resolve(), *sorted(ART.glob("wpss[0-9]*/lock")), *sorted(ART.glob("usbreturn[0-9]*/lock"))]:
            lock = stack.enter_context(path.open("rb"))
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        return run(args.reboot_system, args.boot, args.original_boot)

if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, RuntimeError, subprocess.TimeoutExpired) as exc:
        print("停止，未重试。", "ADB 超时" if isinstance(exc, subprocess.TimeoutExpired) else exc, file=sys.stderr)
        sys.exit(2)
