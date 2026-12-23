#!/usr/bin/env python3
"""T733 UEFI USB CDC client. No option selects anything by default."""
import argparse
import fcntl
import os
from pathlib import Path
import runpy
import re
import select
import subprocess
import sys
import termios
import time
import tty

def find_port():
    matches = []
    for path in Path("/sys/class/tty").glob("ttyACM*"):
        for usb in path.resolve().parents:
            try:
                if (usb / "serial").read_text().strip() != "T733UEFI001":
                    continue
                if ((usb / "idVendor").read_text().strip(), (usb / "idProduct").read_text().strip(),
                    (usb / "product").read_text().strip()) == ("1209", "0001", "T733 Boot Menu"):
                    matches.append((Path("/dev") / path.name, usb))
                    break
            except OSError:
                continue
    if len(matches) > 1:
        raise RuntimeError("发现多个 UEFI 串口，停止")
    return matches[0] if matches else None

def request(fd, command):
    message = b"T733 " + command + b"\n"
    if os.write(fd, message) != len(message):
        raise RuntimeError("串口写入不完整")
    end = time.monotonic() + 3
    data = bytearray()
    while len(data) < 64:
        if not select.select([fd], [], [], max(0, end - time.monotonic()))[0]:
            raise TimeoutError("未收到完整应答")
        chunk = os.read(fd, 64)
        if not chunk:
            raise RuntimeError("应答前串口已断开")
        data.extend(chunk)
        if b"\n" in data:
            return bytes(data)
    raise RuntimeError("串口应答过长")

def exchange(fd, target, *, last=False):
    if last and target is not None:
        raise RuntimeError("诊断查询不能选择启动项")
    fcntl.flock(fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
    tty.setraw(fd, termios.TCSANOW)
    attrs = termios.tcgetattr(fd)
    attrs[4] = attrs[5] = termios.B115200
    termios.tcsetattr(fd, termios.TCSANOW, attrs)
    termios.tcflush(fd, termios.TCIFLUSH)
    if last:
        # LAST never arms a menu entry, even on older firmware.
        report = request(fd, b"LAST")
        if report == b"T733 LAST FRESH\n":
            print("新菜单实例，未记录到本实例内的启动返回")
            return
        if report == b"T733 REJECT\n":
            raise RuntimeError("当前菜单不支持 LAST 查询")
        item = re.fullmatch(rb"T733 LAST RETURNED ([0-5]) ([0-9A-F]{16})\n", report)
        if not item:
            raise RuntimeError("启动返回报告格式不符")
        stage = ("入口检查", "设备树", "初始内存盘", "加载协议", "内核扩展", "加载器调用")[int(item[1])]
        print("同一菜单内启动调用已返回，阶段 %s，EFI_STATUS 0x%s" % (stage, item[2].decode()))
        return
    status = request(fd, b"STATUS")
    if status not in (b"T733 MENU 1 STOCK\n", b"T733 MENU 1 STOCK TEST\n",
                      b"T733 MENU 2 STOCK TWRP\n", b"T733 MENU 2 STOCK TEST TWRP\n"):
        raise RuntimeError("串口身份或协议不匹配")
    print(status.decode().strip(), flush=True)
    if target is None:
        return
    selection = {"stock": b"STOCK", "test": b"TEST", "twrp": b"TWRP"}[target]
    if selection not in status.split()[3:]:
        raise RuntimeError("菜单未提供该启动项")
    if request(fd, b"BOOT " + selection) != b"T733 OK " + selection + b"\n":
        raise RuntimeError("未收到匹配的启动确认")
    print(f"UEFI 已接受 {selection.decode()} 请求，等待同一 USB 端口重新枚举", flush=True)

def verify_recovery(usb, number):
    root = Path(__file__).resolve().parent
    host = runpy.run_path(str(root / "twrp-usb.py"))
    # ADB can come up later than USB. Only wait for readiness, never resend BOOT.
    for _ in range(40):
        if (usb / "devnum").read_text().strip() != number:
            raise RuntimeError("等待 TWRP 时 USB 设备发生变化")
        try:
            serial, port = host["target"]()
        except RuntimeError:
            time.sleep(0.5)
            continue
        if port.resolve() != usb.resolve():
            raise RuntimeError("配对的 TWRP 端口不符")
        if host["adb"]("-s", serial, "shell", "grep 'I:Set page:' /tmp/recovery.log | tail -1") in (
                "I:Set page: 'main2'", "I:Set page: 'main'"):
            boot_hash = host["adb"]("-s", serial, "shell", "sha256sum /dev/block/sda19", timeout=12).partition(" ")[0]
            if boot_hash not in (host["MENU_V2"], host["MENU_DIAG"], host["MENU_LAST"]):
                raise RuntimeError("目标 BOOT 不含 TWRP 菜单")
            host["run"](False, expected_boot=boot_hash)
            if host["target"]() != (serial, port) or (usb / "devnum").read_text().strip() != number:
                raise RuntimeError("复核期间设备变化")
            reason = host["adb"]("-s", serial, "shell",
                                "od -An -tu1 /sys/bus/nvmem/devices/nvmem0/restart")
            if reason != "0":
                raise RuntimeError("重启原因未核实已清零")
            print("TWRP_READY 已核实配对设备、菜单 v2、TWRP 首页和重启原因清零")
            return 0
        time.sleep(0.5)
    raise RuntimeError("未能确认配对的 TWRP 首页")

def observe_boot(usb, original_devnum, polls=120, recovery=False):
    # The sysfs pathname may be reused when the board reboots into the menu.
    # Never mistake the original menu for a second enumeration.
    for _ in range(polls):
        found = False
        try:
            current = (usb / "devnum").read_text().strip()
            if recovery and current.isdecimal() and current != original_devnum:
                found = ((usb / "idVendor").read_text().strip(), (usb / "idProduct").read_text().strip()) == ("18d1", "d001")
            if (current.isdecimal() and current != original_devnum and
                    (usb / "idVendor").read_text().strip() == "1209" and
                    (usb / "idProduct").read_text().strip() == "0001"):
                serial = (usb / "serial").read_text().strip()
                if serial == "T733DBG001" and recovery:
                    raise RuntimeError("意外进入系统，停止")
                if serial == "T733DBG001":
                    print("已发现系统诊断口，尚未验证桌面")
                    return 0
                if serial == "T733UEFI001":
                    print("MENU_RETURN 菜单串口已重新枚举，停止", file=sys.stderr)
                    return 4
        except OSError:
            pass
        if found:
            return verify_recovery(usb, current)
        time.sleep(0.5)
    print("未确认目标 USB 设备，启动结果待确认", file=sys.stderr)
    return 3

def main():
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    action = parser.add_mutually_exclusive_group()
    action.add_argument("--last", action="store_true", help="只读查询当前菜单实例内的上次返回")
    action.add_argument("--boot", choices=["stock", "test", "twrp"])
    parser.add_argument("--wait", type=int, default=0, help="等待 UEFI 枚举的秒数")
    parser.add_argument("--usb-port", help="只接受指定 USB 拓扑端口，如 1-2")
    args = parser.parse_args()
    if not 0 <= args.wait <= 300:
        parser.error("--wait 必须在 0 到 300 之间")
    deadline = time.monotonic() + args.wait
    while True:
        found = find_port()
        if found and os.access(found[0], os.R_OK | os.W_OK):
            break
        if time.monotonic() >= deadline:
            raise RuntimeError("菜单串口权限不足" if found else "未发现 T733 UEFI 串口")
        time.sleep(0.25)
    path, usb = found
    if args.usb_port and usb.name != args.usb_port:
        raise RuntimeError("UEFI 与原 TWRP 端口不一致")
    fd = os.open(path, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK | os.O_NOFOLLOW)
    try:
        if find_port() != found or os.fstat(fd).st_rdev != path.stat().st_rdev:
            raise RuntimeError("USB 端口已变更")
        original_devnum = (usb / "devnum").read_text().strip()
        if not original_devnum.isdecimal():
            raise RuntimeError("无法确认 USB 设备编号")
        exchange(fd, args.boot, last=args.last)
        if args.boot:
            # A reply on bulk IN can reach the host before the next UEFI
            # poll processes TX completion. A last-close while still attached
            # may issue a new CDC control transfer during controller teardown.
            # Wait passively for hangup, never read/write or resend BOOT.
            notice = select.poll()
            notice.register(fd, select.POLLHUP | select.POLLERR)
            if not notice.poll(5000):
                print("菜单串口未及时断开，仅继续观察，不重发请求", file=sys.stderr)

    finally:
        os.close(fd)
    if not args.boot:
        return 0
    return observe_boot(usb, original_devnum, recovery=args.boot == "twrp")

if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, RuntimeError, subprocess.TimeoutExpired, termios.error) as error:
        print("停止，不自动重试。", error, file=sys.stderr)
        sys.exit(2)
