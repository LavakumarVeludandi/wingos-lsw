# shot.py RUN PROGRAM [ARGS...]: a Linux program on the lab's hidden GNOME Shell, driven by $STEPS as
# in lab.py (TITLE names its window); the steps' log goes to frames/RUN/steps.log. For lsw-ui:
#   TITLE=Windows STEPS='[["wait",3000],["shot","/tmp/home.png"]]' python3 shot.py ui1 ~/.cache/lsw-lab/ui-build/lsw-ui
# The program keeps your own settings (it reads lsw's machines); only the shell gets the lab's. DARK=1: dark style. BUTTONS: the window buttons
# (as GNOME's button-layout; yours by default).
import json, os, pathlib, shutil, subprocess, sys, time
HERE = os.path.dirname(os.path.realpath(__file__)); R = os.path.realpath(HERE + '/../..'); C = os.path.expanduser('~/.cache/lsw-lab')
run, program = sys.argv[1], sys.argv[2:]
frames = f'{C}/frames/{run}'; shutil.rmtree(frames, ignore_errors=True); os.makedirs(frames)
os.makedirs(C + '/rt', exist_ok=True); os.chmod(C + '/rt', 0o700)
steps = f'{C}/steps.log'; open(steps, 'w').close()
g = C + '/gshell'; ext = f'{g}/data/gnome-shell/extensions/drive@lab'; os.makedirs(ext, exist_ok=True); os.makedirs(f'{g}/config/glib-2.0/settings', exist_ok=True)
shutil.copy(HERE + '/extension/extension.js', ext)
version = subprocess.run(['gnome-shell', '--version'], capture_output=True, text=True).stdout.split()[-1].split('.')[0]
json.dump({'uuid': 'drive@lab', 'name': 'drive', 'description': 'lab', 'shell-version': [version]}, open(ext + '/metadata.json', 'w'))
dark = os.environ.get('DARK') == '1'
open(f'{g}/config/glib-2.0/settings/keyfile', 'w').write("[org/gnome/shell]\nenabled-extensions=['drive@lab']\ndisable-user-extensions=false\nwelcome-dialog-last-shown-version='999'\n"
                                                          f"[org/gnome/desktop/interface]\nenable-hot-corners=false\ncolor-scheme='{'prefer-dark' if dark else 'prefer-light'}'\n"
                                                          f"[org/gnome/desktop/wm/preferences]\nbutton-layout='{os.environ.get('BUTTONS', 'appmenu:minimize,maximize,close')}'\n")
base = dict(os.environ, XDG_RUNTIME_DIR=C + '/rt', WAYLAND_DISPLAY='lab', STEPLOG=steps)
base.pop('DBUS_SESSION_BUS_ADDRESS', None)
# What the bus starts (the portals: light or dark) reads the lab's settings, as the shell does.
bus = subprocess.Popen(['dbus-daemon', '--session', '--nofork', '--print-address=1'], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True,
                       env=dict(base, XDG_CONFIG_HOME=g + '/config', GSETTINGS_BACKEND='keyfile'))
base['DBUS_SESSION_BUS_ADDRESS'] = bus.stdout.readline().strip()
shell_env = dict(base, XDG_CONFIG_HOME=g + '/config', XDG_DATA_HOME=g + '/data', GSETTINGS_BACKEND='keyfile', STEPS=os.environ.get('STEPS', '[]'))
shell = subprocess.Popen(['gnome-shell', '--headless', '--wayland', '--no-x11', '--wayland-display', 'lab', '--virtual-monitor', os.environ.get('SCREEN', '1600x1000')],
                         stdout=open(C + '/shell.log', 'wb'), stderr=subprocess.STDOUT, env=shell_env)
for _ in range(100):
    if os.path.exists(C + '/rt/lab'):
        break
    time.sleep(.2)
app_env = dict(base, QT_QPA_PLATFORM='wayland', QT_FORCE_STDERR_LOGGING='1', LSW_COMMAND=os.environ.get('LAB_LSW', R + '/cli/lsw'), LSW_APP=R + '/cli/lsw-app',
               LD_LIBRARY_PATH=C + '/strata-sdk/lib64', GTK_THEME='Adwaita:dark' if dark else os.environ.get('GTK_THEME', ''))
app = subprocess.Popen(program, stdout=open(f'{C}/{run}.log', 'wb'), stderr=subprocess.STDOUT, env=app_env)
end = time.time() + int(os.environ.get('MAX', '60'))
while time.time() < end and app.poll() is None and ' end\n' not in open(steps).read() and 'FAILED' not in open(steps).read():
    time.sleep(.5)
shutil.copy(steps, frames)
app.terminate()
try:
    app.wait(10)
except subprocess.TimeoutExpired:
    app.kill()
shell.terminate(); shell.wait(); bus.terminate()
for f in ('lab', 'lab.lock'):
    pathlib.Path(C + '/rt/' + f).unlink(missing_ok=True)
print(open(steps).read())
