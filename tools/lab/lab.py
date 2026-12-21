# lab.py SCRIPT.ps1 RUN: share/SCRIPT.ps1 as an app in a test Windows, on a hidden screen. See README.md.
import importlib.machinery as M, importlib.util as U, sys, os, subprocess, time, pathlib, shutil, json
sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.realpath(__file__)); R = os.path.realpath(HERE + '/../..'); C = os.path.expanduser('~/.cache/lsw-lab')
l = M.SourceFileLoader('lsw', R + '/cli/lsw'); s = U.spec_from_loader('lsw', l); m = U.module_from_spec(s); l.exec_module(m)
name = os.environ.get('VMNAME', 'lswtest-new'); x = m.load()['machines'][name]; pw = m.lookup_password(name)
script, run = sys.argv[1:3]
for d in ('share', 'drop', 'out', 'rt'):
    os.makedirs(f'{C}/{d}', exist_ok=True)
os.chmod(C + '/rt', 0o700)
for f in os.listdir(HERE + '/share'):
    shutil.copy(f'{HERE}/share/{f}', f'{C}/share/{f}')
frames = f'{C}/frames/{run}'; shutil.rmtree(frames, ignore_errors=True); os.makedirs(frames)
lane = None if os.environ.get('NOLANE') else m.open_lane(x)
ps = r"C:\Windows\System32\WindowsPowerShell\v1.0\powershell.exe"
lines = m.connection_lines(x) + [rf"/app:program:{ps},name:Test,cmd:-NoProfile -STA -WindowStyle Hidden -ExecutionPolicy Bypass -File \\tsclient\lab\{script}",
                                 f"/drive:lab,{C}/share", f"/drive:lsw-setup,{C}/share", f"/drive:lsw-drop,{C}/drop", f"/drive:lsw-out,{C}/out", f"/p:{pw}"] + os.environ.get("RDP", "").split()
out = pathlib.Path(C + '/share/out.txt'); out.write_text(''); pathlib.Path(C + '/share/stop.txt').unlink(missing_ok=True)
log = open(f'{C}/{run}.log', 'wb'); steps = f'{C}/steps.log'; open(steps, 'w').close()
env = dict(os.environ, XDG_RUNTIME_DIR=C + '/rt', WAYLAND_DISPLAY='lab', QT_QPA_PLATFORM='wayland', LSW_DEBUG='1', QT_FORCE_STDERR_LOGGING='1',
           LSW_TEST_TITLE='lsw-lab', LSW_TEST_FRAMES=frames, STEPLOG=steps)
env.pop('DBUS_SESSION_BUS_ADDRESS', None)
if os.environ.get('NOFRAMES'):
    env.pop('LSW_TEST_FRAMES')  # Saving every picture costs time: off for measuring.
bus = subprocess.Popen(['dbus-daemon', '--session', '--nofork', '--print-address=1'], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, env=env, text=True)
env['DBUS_SESSION_BUS_ADDRESS'] = bus.stdout.readline().strip()
screen = os.environ.get('SCREEN', '1600x1000')
if os.environ.get('GSHELL'):
    g = C + '/gshell'; ext = f'{g}/data/gnome-shell/extensions/drive@lab'; os.makedirs(ext, exist_ok=True); os.makedirs(f'{g}/config/glib-2.0/settings', exist_ok=True)
    shutil.copy(HERE + '/extension/extension.js', ext)
    version = subprocess.run(['gnome-shell', '--version'], capture_output=True, text=True).stdout.split()[-1].split('.')[0]
    json.dump({'uuid': 'drive@lab', 'name': 'drive', 'description': 'lab', 'shell-version': [version]}, open(ext + '/metadata.json', 'w'))
    open(f'{g}/config/glib-2.0/settings/keyfile', 'w').write("[org/gnome/shell]\nenabled-extensions=['drive@lab']\ndisable-user-extensions=false\nwelcome-dialog-last-shown-version='999'\n[org/gnome/desktop/interface]\nenable-hot-corners=false\n")
    env.update(XDG_CONFIG_HOME=g + '/config', XDG_DATA_HOME=g + '/data', GSETTINGS_BACKEND='keyfile', STEPS=os.environ.get('STEPS', '[]'))
    shell = ['gnome-shell', '--headless', '--wayland', '--no-x11', '--wayland-display', 'lab', '--virtual-monitor', screen]
else:
    shell = ['mutter', '--headless', '--wayland', '--no-x11', '--wayland-display', 'lab', '--virtual-monitor', screen]
mut = subprocess.Popen(shell, stdout=open(C + '/shell.log', 'wb'), stderr=subprocess.STDOUT, env=env)
for _ in range(100):
    if os.path.exists(C + '/rt/lab'):
        break
    time.sleep(.2)
c = subprocess.Popen([os.environ.get('CLIENT', C + '/build/lsw-client'), *(['--no-tray-icons'] if os.environ.get('NOTRAY') else []), *(['--bridge-setup', 'install'] if os.environ.get('INSTALL') else []), '--app-id', 'lsw-lab',
                      '--title', 'Lab', '--program', os.environ.get('IMAGE', 'powershell.exe'), '--drop-dir', C + '/drop', '--out-dir', C + '/out',
                      *(['--lane', str(lane[0].fileno()), lane[1]] if lane else []), '/args-from:stdin'],
                     stdin=subprocess.PIPE, stdout=log, stderr=log, env=env, pass_fds=[lane[0].fileno()] if lane else [])
if lane:
    lane[0].close()
c.stdin.write(('\n'.join(lines) + '\n').encode()); c.stdin.close()
done = False; end = time.time() + int(os.environ.get('MAX', '120'))
while time.time() < end and c.poll() is None:
    text = out.read_text('utf-8-sig', errors='replace')
    if 'done' in text or (os.environ.get('GSHELL') and (' end\n' in open(steps).read() or 'FAILED' in open(steps).read())):
        done = True
        break
    time.sleep(.5)
pathlib.Path(C + '/share/stop.txt').write_text('x'); time.sleep(2)
shutil.copy(steps, frames)
print('lane', bool(lane), 'finished', done, 'client', c.poll(), 'frames', len(os.listdir(frames)))
c.terminate()
try:
    c.wait(10)
except subprocess.TimeoutExpired:
    c.kill()
mut.terminate(); mut.wait(); bus.terminate()
for f in ('lab', 'lab.lock'):
    pathlib.Path(C + '/rt/' + f).unlink(missing_ok=True)
print(out.read_text('utf-8-sig', errors='replace').replace('\r', ''))
if os.environ.get('GSHELL'):
    print(open(steps).read())
