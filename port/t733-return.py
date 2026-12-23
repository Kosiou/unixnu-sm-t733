#!/usr/bin/env -S .venv/bin/python3 -B
"""One signed USB request from the active WPSS entry. Default is read-only."""
import argparse
import fcntl
import hmac
import os
from pathlib import Path
import re
import runpy
import subprocess
import sys
import time
import serial
from serial.tools import list_ports

ROOT = Path(__file__).resolve().parent
RADIO_VERSIONS = runpy.run_path(str(ROOT / 'rebuild76/wifi/radio_versions.py'))
CONTROL_LOCK = ROOT / 'device/build/usbreturn-control.lock'
USB = Path('/sys/bus/usb/devices')
PANIC_MARKERS = (b'T733 PANIC', b'panic(cpu', b'initproc exited')
# During the authenticated exchange keep only fixed, numeric status messages.
# Never log a challenge, response, echoed input or diagnostic device metadata.
DRAIN_RECORD = re.compile(
    rb'T733 (?:RETURN (?:PMK8350 read=-?\d+ reason=\d+|draining wifi|accepted|stopped(?: wifi(?: timeout| or reason)?)?|denied|unavailable)'
    # The radio owner releases the W9021 before publishing return_ready.
    # Keep only fixed power and HID summary fields, never input samples.
    rb'|pen: (?:restored lines=[0-3]|stop timeout state=[0-6]'
    rb'|HID stage=(?:[0-9]|1[01]) match=[0-9a-f]{1,2} polls=\d{1,3}'
    rb'|HID final reports=\d{1,10} hover=\d{1,10} contact=\d{1,10} releases=\d{1,10} pending=[01]'
    rb' hid=\d{1,10} retry=\d{1,10} last=[0-9a-f]{1,8} cause=[0-5] result=-?\d{1,10}'
    rb'|handoff failed idle=[01] irq=[01] normal=[01]|pin release failed'
    rb'|supply timeout op=[0-6] slot=(?:9|1[0-5])'
    rb'|vote op=[0-6] slot=(?:9|1[0-5]) answer=[0-9a-f]{1,8} status=[0-9a-f]{1,8} irq=[0-9a-f]{1,8} polls=\d{1,3} valid=[01]'
    rb'|rail release sent=\d{1,2} completed=\d{1,2} clear=\d{1,2} changed=[01] enabled=[01] blocked=[01] safe=[01])'
    rb'|BT: stage=2 mapped=[01] votes=(?:-[12]|[0-7]) mux=[a-f0-9]{1,7} out=[a-f0-9]{1,2}'
    rb' irq=[a-f0-9]{1,2} owner=[a-f0-9]{1,2} valid=[a-f0-9]{1,2} high=[a-f0-9]{1,2}'
    rb' latch=[a-f0-9]{1,2} changed=[a-f0-9]{1,2}'
    rb'|SE7: stage=2 clock=(?:-[12]|0 ahb=[a-f0-9]{1,8}/[a-f0-9]{1,8} branch=[a-f0-9]{1,8}'
    rb' cmd=[a-f0-9]{1,8} cfg=[a-f0-9]{1,4} m=[a-f0-9]{1,4} n=[a-f0-9]{1,4} d=[a-f0-9]{1,4})'
    rb'|WLAN (?:step=\d+ warnings=\d+ errors=\d+ unknown=\d+ closed=\d+ early=\d+ wire=\d+ pending=[01]'
    rb'|phase=\d+ normal=\d+ off=\d+ bus=\d+ fail=\d+ irq=\d+ denied=\d+'
    rb'|state=\d+ channels=\d+ stations=\d+ error=-?\d+|PAS begin=6'
    rb'|SCM op=6 resumes=\d+ busy_retries=\d+ pending=[01]|PAS op=6 transport=-?\d+ rc=(?:-?\d+|unknown)'
    rb'|inactive=[01] pending=[01] processor=[01] dma_empty=[01]'
    rb'|no_host=[01] launch_failed=[01] irq_unused=[01] pending=[01] processor=[01] armed=[01] dma_off=[01]'
    rb'|pas_init=[01] started=[01] safe=[01] runner=-?\d+'
    rb'|drain=[01] pas=[01] rails=[01] off=[01] detach=[01] clean=[01]'
    rb'|return_ready=[01]|worker result=\d+))$')

def drain_records(log, data):
    *lines, partial = re.split(rb'[\r\n\0]', data)
    for line in lines:
        match = DRAIN_RECORD.search(line)
        if match:
            log.write(match[0]+b'\n')
    log.flush()
    return partial[-512:]

def find():
    match = [p for p in list_ports.comports() if
             (p.vid, p.pid, p.serial_number, p.product) ==
             (0x1209, 1, 'T733DBG001', 'T733 Kernel Log and Ethernet')]
    if len(match) != 1:
        raise RuntimeError('系统串口缺失或不唯一')
    p = match[0]
    usb = USB / p.location.split(':')[0]
    if usb.resolve() not in (Path('/sys/class/tty') / p.name).resolve().parents:
        raise RuntimeError('端口路径不匹配')
    return p.device, usb, (usb/'devnum').read_text().strip()

def query(port, message, pattern, seconds=5, *, drain_log=None):
    # A full 256-process page exceeds the usual reply window.
    window = 65536 if message == b'tasks SpringBoard' else 16384
    data = b''
    partial = b''
    limit = time.monotonic() + seconds
    if port.write(message+b'\n') != len(message)+1:
        raise RuntimeError('串口写入不完整')
    printed=False
    waiting=False
    while time.monotonic() < limit:
        chunk = port.read(min(8192, max(1,port.in_waiting)))
        data = (data + chunk)[-window:]
        reply = re.search(pattern + rb'\r?\n', data)
        if drain_log is not None and chunk:
            # A delayed host read can include both the ACK and initial
            # shutdown output. Only the authenticated exchange is filtered.
            end = len(chunk) if not reply else len(chunk)-(len(data)-reply.end())
            if not 0<=end<=len(chunk):
                raise RuntimeError('返回应答不属于当前读取')
            partial = drain_records(drain_log, partial+chunk[:end])
        if any(marker in data for marker in PANIC_MARKERS):
            if drain_log is not None:
                drain_log.write(b'T733 PANIC during return request\n')
                drain_log.flush()
            raise RuntimeError('检测到系统崩溃，停止返回流程')
        if message.startswith(b'return recovery ') and not printed:
            status=re.search(rb'T733 RETURN PMK8350 read=(-?[0-9]+) reason=([0-9]+)\r?\n',data)
            if status:
                print('PMK8350 read=%s reason=%s' % (status[1].decode(),status[2].decode()),flush=True)
                printed=True
        if message.startswith(b'return recovery ') and not waiting and re.search(
                rb'T733 RETURN draining wifi\r?\n', data):
            waiting=True
            limit=time.monotonic()+185
            print('无线驱动正在停机，等待内核确认，不会重发命令', flush=True)
        if re.search(rb'T733 RETURN (?:stopped|denied|unavailable)', data):
            raise RuntimeError('内核停止重启流程' if waiting else '内核未接受命令')
        if reply:
            if drain_log is not None and reply.end()<len(data):
                drain_log.write(data[reply.end():])
                drain_log.flush()
            return reply
    raise TimeoutError('没有收到预期应答')

def observe(usb, number, build):
    deadline = time.monotonic() + 135
    while time.monotonic() < deadline:
        time.sleep(1)
        try:
            if (usb/'devnum').read_text().strip() == number:
                continue
            vidpid = ':'.join((usb/idfile).read_text().strip() for idfile in ('idVendor','idProduct'))
            sn = (usb/'serial').read_text().strip()
        except OSError:
            continue
        if vidpid == '1209:0001' and sn == 'T733UEFI001':
            # Only after the kernel accepted this authenticated recovery
            # request and left the USB bus. Never resend a kernel request
            # or attempt another menu selection after this one.
            if build != RADIO_VERSIONS['TAG'] or usb.name != runpy.run_path(str(ROOT/'pairing.py'))['usb_port']():
                raise RuntimeError('已回 UEFI 菜单，未到 TWRP')
            print('已回到同端口 UEFI，核对菜单后单次选择 TWRP', flush=True)
            return subprocess.run([sys.executable, str(ROOT/'t733-menu.py'),
                                   '--wait','8','--usb-port',usb.name,'--boot','twrp'],
                                  timeout=110).returncode
        if vidpid == '1209:0001' and sn == 'T733DBG001':
            raise RuntimeError('系统串口重新枚举，未到 TWRP')
        if vidpid == '18d1:d001':
            print('TWRP USB 已出现，等待 ADB 就绪', flush=True)
            for _ in range(30):
                result = subprocess.run(['adb','get-state'], capture_output=True, timeout=6)
                if result.returncode == 0 and result.stdout.strip()==b'recovery':
                    time.sleep(4)
                    return subprocess.run([ROOT/'twrp-usb.py'],timeout=45).returncode
                time.sleep(1)
            raise RuntimeError('ADB 未就绪')
    raise TimeoutError('未确认目标 USB 重新枚举')

def truncated_desktop(snapshot, boot):
    """Cross-check a full 256-row page with the same boot's process records."""
    begin = re.findall(rb'T733 TASKS: begin processes=256 examined=(\d+) exec_or_dead_skipped=(\d+) '
                       rb'truncated=1 time_limit=0;', snapshot)
    if (len(begin) != 1 or int(begin[0][0]) != 256 + int(begin[0][1])
            or snapshot.count(b'T733 TASKS: begin ') != 1
            or snapshot.count(b'T733 FOCUS: ') != 1
            or not re.search(rb'T733 FOCUS: name=SpringBoard observed=0\r?\n', snapshot)
            or b'T733 RETURN ' in snapshot or any(m in snapshot or m in boot for m in PANIC_MARKERS)):
        return False
    rows = re.findall(rb'T733 PROC: pid=(\d+) name=([^\r\n\0]{1,63}?) pstat=(\d+) threads=(\d+) '
                      rb'focus=0 task_busy=([01]) name_busy=([01]) truncated=([01])\r?\n', snapshot)
    if len(rows) != 256 or len({r[0] for r in rows}) != 256 or snapshot.count(b'T733 PROC: ') != 256:
        return False
    for name in (b'SpringBoard', b'backboardd', b'runningboardd', b'configd', b'wifid'):
        events = re.findall(rb'NativeProcess: ([a-z_-]+) pid=([1-9]\d*) name=' + name + rb'\b', boot)
        if len(events) != 1 or events[0][0] != b'exec-success':
            return False
        pid = events[0][1]
        found = [r for r in rows if r[0] == pid or r[1] == name]
        if name == b'SpringBoard':
            if found:
                return False
        elif (len(found) != 1 or found[0][:3] != (pid, name, b'2') or int(found[0][3]) < 1
              or found[0][4:] != (b'0', b'0', b'0')):
            return False
    return True


def confirm_desktop(port, build, capture, usb, number):
    if capture is None:
        query(port,b'tasks SpringBoard',rb'T733 FOCUS: name=SpringBoard observed=1')
        print('系统串口及 SpringBoard 已确认', flush=True)
        return
    if (build != RADIO_VERSIONS['TAG'] or number != capture[1] or usb.name != runpy.run_path(str(ROOT/'pairing.py'))['usb_port']()
            or not re.fullmatch(r't733-[0-9]{8}T[0-9]{6}\.[0-9]{6}Z\.raw', capture[0])):
        raise RuntimeError('启动记录与 USB 会话不符')
    directory = ROOT / 'logs/t733-console'
    cap = directory / capture[0]
    if (cap != max(directory.glob('t733-*.raw')) or cap.is_symlink() or not cap.is_file()
            or cap.stat().st_mtime_ns <= (ROOT/'device/build'/build/'verified').stat().st_mtime_ns):
        raise RuntimeError('启动记录不是有效的最新会话')
    version = int(build[4:])
    if version < 64:
        answer = query(port, b'tasks SpringBoard', rb'T733 FOCUS: name=SpringBoard observed=([01])')
        if answer[1] == b'1':
            print('系统串口及 SpringBoard 已确认', flush=True)
            return
    boot = cap.read_bytes()
    sys.path.insert(0, str(ROOT / 'rebuild76/wifi'))
    try:
        import return_after_stop as audit
        import ufs_report
        if version >= 64:
            # A process page holds at most 256 tasks. A busy desktop can
            # push even long-lived daemons off the page. Bind the live
            # port to the last collector snapshot of this boot instead.
            audit.orderly(boot, build)
            parts = list(ufs_report.PART.finditer(boot))
            if len(parts) < 4 or len(parts) % 4 or boot.count(ufs_report.PREFIX) != len(parts):
                raise ValueError('Missing or incomplete host UFS observation')
            prior = ufs_report.decode(boot[parts[-4].start():], version)
            if not prior['healthy']:
                raise ValueError('Collector recorded unhealthy UFS state')
        elif b'T733 WLAN worker result=5' in boot:
            audit.check(boot, build)
        else:
            audit.serving(boot, build)
        if version < 64 and not truncated_desktop(answer.string, boot):
            raise RuntimeError('未能从截断的进程页核对当前启动')
        tail = ufs_report.TAIL if version >= 50 else ufs_report.OLD_TAIL
        fresh = query(port, b'ufs', rb'(?:' + tail + b'|' + ufs_report.BUSY + b')')
        if int(build[4:]) >= 55 and ufs_report.busy_only(fresh.string):
            time.sleep(.25)
            if cap.read_bytes() != boot or find()[1:] != (usb, number):
                raise RuntimeError('存储查询期间会话变化')
            fresh = query(port, b'ufs', rb'(?:' + tail + b'|' + ufs_report.BUSY + b')')
        audit.cycle.fresh_ufs(fresh.string, build)
        if version >= 64:
            live = ufs_report.decode(fresh.string, version)
            if (live['sequence'] <= prior['sequence'] or
                    any(live[key] < prior[key] for key in ufs_report.TOTALS) or
                    any(live[key] != prior[key] for key in ('slots', 'normal')) or
                    b'T733 RETURN ' in fresh.string or b'T733 shutdown: event=' in fresh.string):
                raise ValueError('USB and UFS observations do not belong to this boot')
    except (AssertionError, ValueError) as exc:
        raise RuntimeError('当前会话或存储报告未通过复核') from exc
    finally:
        sys.path.pop(0)
    if cap.read_bytes() != boot or cap != max(directory.glob('t733-*.raw')) or find()[1:] != (usb, number):
        raise RuntimeError('启动记录或端口已变化')
    if version >= 64:
        print('已核对本次桌面启动记录、同一串口及最新 UFS 队列', prior['sequence'],
              live['sequence'], live['submitted'], live['completed'], live['active'], flush=True)
    else:
        print('进程列表达到上限，已核对本次桌面启动记录、四个实时系统服务和新 UFS 报告', flush=True)


def main():
    parser=argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument('--recovery', action='store_true')
    parser.add_argument('--usb-port',required=True)
    parser.add_argument('--build', choices=['usbreturn01','usbreturn02',*RADIO_VERSIONS['TAGS']], default='usbreturn02',
                        help='默认 usbreturn02，旧版 usbreturn01 仅支持只读检查')
    parser.add_argument('--desktop-capture', nargs=2, metavar=('BASENAME', 'USB_DEVNUM'),
                        help='同一会话的启动记录和 USB 枚举号，仅用于核对截断的进程列表')
    args=parser.parse_args()
    if args.recovery and args.build == 'usbreturn01':
        parser.error('usbreturn01 实测会回到 UEFI，已停止重启请求')
    if args.recovery and args.build.startswith('wpss') and int(args.build[4:])>=30 and args.build!=RADIO_VERSIONS['TAG']:
        parser.error('此版无线驱动已停用，只能读取状态')
    key_path=ROOT/'device/build'/args.build/'return.key'
    if (ROOT/'logs/t733-console/control.sock').exists():
        raise RuntimeError('采集器占用串口，请先停止采集')
    path, usb, number = find()
    if usb.name != args.usb_port:
        raise RuntimeError('USB 端口不符')
    with serial.Serial(path,115200,timeout=.1,write_timeout=1,exclusive=True) as port:
        if find() != (path, usb, number) or os.fstat(port.fileno()).st_rdev != Path(path).stat().st_rdev:
            raise RuntimeError('设备已更换')
        port.reset_input_buffer()
        query(port,b'\nping',rb'T733 DEBUG: pong T733DBG001')
        confirm_desktop(port, args.build, args.desktop_capture, usb, number)
        if not args.recovery:
            return 0
        if key_path.is_symlink() or key_path.stat().st_mode & 0o077 or key_path.stat().st_uid!=os.getuid():
            raise RuntimeError('本机密钥权限不符合要求')
        key=key_path.read_bytes()
        if len(key)!=32:
            raise RuntimeError('无效密钥')
        reply=query(port,b'return challenge',rb'T733 RETURN v1 ([0-9a-f]{32})')
        nonce=bytes.fromhex(reply.group(1).decode())
        tag=hmac.digest(key,nonce,'sha256').hex().encode()
        if not any(nonce) or find()!=(path, usb, number):
            raise RuntimeError('无效挑战或 USB 设备已变化')
        # Send precisely once. Record the PMIC preflight reply even if the
        # worker rejects the previous reason. Never print the response tag.
        sent=b'return recovery '+tag
        with (ROOT/'logs'/('return-'+str(time.time_ns())+'.raw')).open('xb') as log:
            print('关机记录',Path(log.name).name,flush=True)
            accepted=query(port,sent,rb'T733 RETURN accepted',drain_log=log)
            print('内核已受理一次有序重启，等待同一端口出现 TWRP', flush=True)
            until=time.monotonic()+50
            # The first bytes of a panic may arrive with the acknowledgement.
            tail=accepted.string[accepted.end():][-32:]
            panic=False
            try:
                while time.monotonic()<until:
                    chunk=port.read(4096)
                    if not chunk:continue
                    log.write(chunk)
                    log.flush()
                    tail+=chunk
                    if not panic and any(marker in tail for marker in PANIC_MARKERS):
                        panic=True
                        print('关机期间检测到内核崩溃，停止发送指令',flush=True)
                        until=min(until,time.monotonic()+2)
                    tail=tail[-32:]
            except serial.SerialException:
                pass
            if panic:
                raise RuntimeError('关机时内核崩溃，需复核上次启动记录')
    return observe(usb,number,args.build)

if __name__=='__main__':
    os.umask(0o077)
    try:
        with CONTROL_LOCK.open('a') as lock:
            fcntl.flock(lock,fcntl.LOCK_EX|fcntl.LOCK_NB)
            sys.exit(main())
    except (RuntimeError,OSError,subprocess.TimeoutExpired) as exc:
        sys.exit(f'停止，不自动重试。{exc}')
