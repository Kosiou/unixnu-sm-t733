"""Exercise the production collector on private PTYs. No physical serial I/O."""
from pathlib import Path
import os,subprocess as sp,sys,json,tempfile,select,socket,time
if not __debug__:raise SystemExit('requires assertions')
tool=Path(__file__).resolve().parents[2]/'device/tools/t733-usb-console.py'
# The child sees only the PTY path supplied by this process.
child="""import sys,runpy
from serial.tools import list_ports
from types import SimpleNamespace
DEBUG_DESCRIPTOR='T733DBG001'
dev=sys.argv.pop(1)
assert dev.startswith('/dev/pts/')
list_ports.comports=lambda:[SimpleNamespace(device=dev,vid=0x1209,pid=1,serial_number=DEBUG_DESCRIPTOR)]
sys.argv=sys.argv[1:]
runpy.run_path(sys.argv[0],run_name='__main__')
"""
def check(option,initial):
    with tempfile.TemporaryDirectory() as tmp:
        folder=Path(tmp)
        master,slave=os.openpty()
        proc=sp.Popen([sys.executable,'-B','-c',child,os.ttyname(slave),tool,'--output',folder,*option],
                      stdout=sp.DEVNULL)
        def ask(name):
            with socket.socket(socket.AF_UNIX,socket.SOCK_STREAM) as client:
                client.settimeout(2)
                client.connect(str(folder/'control.sock'))
                client.sendall(name.encode()+b'\n')
                return json.loads(client.makefile('rb').readline(4096))
        def collect(count):
            data=b''
            while len(data)<count:
                assert select.select([master],[],[],2)[0]
                data+=os.read(master,128)
            return data
        try:
            stop=time.monotonic()+5
            while not list(folder.glob('*.raw')):
                assert proc.poll() is None and time.monotonic()<stop
                time.sleep(.02)
            assert collect(len(initial))==initial
            assert not select.select([master],[],[],.2)[0]
            f,=folder.glob('*.raw')
            prior=b'previous record\n'
            assert os.write(master,prior)==len(prior)
            while ask('host-status')['bytes']!=len(prior):
                assert time.monotonic()<stop
            if '--passive-connect' in option:
                assert ask('ping')==dict(ok=True,sent='ping',response_file=str(f),offset=len(prior))
                assert collect(6)==b'\nping\n'
                assert not select.select([master],[],[],.1)[0]
            sent=ask('ufs')
            assert sent==dict(ok=True,sent='ufs',response_file=str(f),offset=len(prior))
            assert collect(4)==b'ufs\n'
            assert ask('network')==dict(ok=True,sent='network',response_file=str(f),offset=len(prior))
            assert collect(8)==b'network\n'
            assert ask('stop')['ok']
            assert proc.wait(timeout=3)==0
            assert f.read_bytes()==prior
        finally:
            if proc.poll() is None:
                proc.terminate()
                proc.wait(timeout=3)
            os.close(master)
            os.close(slave)
check(['--passive-connect'],b'')
check([],b'status\n')
check(['--replay-on-connect'],b'status\nreplay\n')
print('PASS isolated PTY capture, passive connect, historical modes and command offset')
