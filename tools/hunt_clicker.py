#!/usr/bin/env python3
"""Uses the real program at random: clicks, drags, keys, sketches, tools, menus.

    tools/hunt_clicker.py build/materializr [--minutes 10] [--seed N] [--screens 4]
                          [--projects FOLDER] [--out FOLDER]

Linux only, on virtual screens, with a home folder of its own for each session. Your own
settings, projects and running programs are not touched. Needs Xvfb and python-xlib
(Ubuntu: apt install xvfb python3-xlib). docs/bug-hunt.md says what to do with a find.
"""
import argparse, glob, os, random, re, shutil, signal, struct, subprocess, sys, tempfile, time, zlib

try:
    from Xlib import X, XK, display
    from Xlib.ext import xtest
except ImportError:
    sys.exit('needs python-xlib (Ubuntu: apt install python3-xlib)')

WIDTH, HEIGHT = 1600, 1000

# Where things are in the classic layout on that screen: left, top, right, bottom.
VIEW, MIDDLE = (190, 100, 1285, 920), (450, 250, 1100, 750)
TOOLS, PANELS, TABS, DIALOG = (12, 95, 180, 915), (1296, 100, 1585, 900), (12, 52, 1290, 95), (560, 105, 1285, 620)
VALUES = ('1', '2', '3', '5', '8', '10', '0.5', '15', '-3', '-5', '25', '45')
KEYS = (('z', 'ctrl'), ('z', 'ctrl'), ('y', 'ctrl'), ('Escape',), ('Return',), ('Delete',), ('a', 'ctrl'),
        ('d', 'ctrl'), ('s', 'ctrl'), ('t', 'ctrl'), ('Tab', 'ctrl'), ('w',), ('e',), ('r',), ('f',), ('Tab',))

SETTINGS = """uiLayout = %s
touchMode = false
autosavePeriodic = false
checkForUpdatesOnLaunch = false
showFps = true
"""

# Stands in for the system's file window: takes a name when saving, now and then cancels.
FILE_WINDOW = """#!/bin/bash
for a in "$@"; do [ "$a" = "--version" ] && { echo 3.44.0; exit 0; }; done
cd '%s'
if [[ " $* " == *" --save "* ]]; then echo "$PWD/out$((RANDOM %% 4)).mzr"
elif [ $((RANDOM %% 5)) = 0 ]; then exit 1
else ls -d "$PWD"/* | shuf -n 1; fi
"""


class Screen:
    """A virtual screen with a mouse and a keyboard."""

    def __init__(self, number):
        self.name = ':%d' % number
        self.server = subprocess.Popen(['Xvfb', self.name, '-screen', '0', '%dx%dx24' % (WIDTH, HEIGHT)],
                                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True)
        for _ in range(50):
            time.sleep(.1)
            try:
                self.display = display.Display(self.name)
                break
            except Exception:
                if self.server.poll() is not None:
                    sys.exit('Xvfb does not start on screen %s' % self.name)
        self.root = self.display.screen().root

    def close(self):
        self.display.close()
        self.server.terminate()
        self.server.wait()

    def _event(self, kind, detail):
        xtest.fake_input(self.display, kind, detail)
        self.display.sync()

    def move(self, x, y):
        self.root.warp_pointer(int(x), int(y))
        self.display.sync()

    def key(self, name, *held):
        codes = [self.display.keysym_to_keycode(XK.string_to_keysym(n)) for n in
                 [{'ctrl': 'Control_L', 'shift': 'Shift_L'}[h] for h in held] + [name]]
        for code in codes:
            self._event(X.KeyPress, code)
        time.sleep(.03)
        for code in reversed(codes):
            self._event(X.KeyRelease, code)
        time.sleep(.03)

    def type(self, text):
        for letter in text:
            self.key({'-': 'minus', '.': 'period'}.get(letter, letter))

    def click(self, x, y, button=1, ctrl=False):
        self.move(x, y)
        time.sleep(.06)
        code = self.display.keysym_to_keycode(XK.string_to_keysym('Control_L'))
        if ctrl:
            self._event(X.KeyPress, code)
        self._event(X.ButtonPress, button)
        time.sleep(.05)
        self._event(X.ButtonRelease, button)
        if ctrl:
            self._event(X.KeyRelease, code)
        time.sleep(.06)

    def drag(self, x0, y0, x1, y1, button=1, seconds=.25):
        self.move(x0, y0)
        time.sleep(seconds / 5)
        self._event(X.ButtonPress, button)
        for i in range(1, 11):
            time.sleep(seconds / 10)
            self.move(x0 + (x1 - x0) * i / 10, y0 + (y1 - y0) * i / 10)
        time.sleep(seconds / 10)
        self._event(X.ButtonRelease, button)

    def focus(self):
        for window in self.root.query_tree().children:
            if window.get_attributes().map_state == X.IsViewable:
                self.display.set_input_focus(window, X.RevertToParent, X.CurrentTime)
        self.display.sync()

    def picture(self):
        """The pixels, without the mouse pointer."""
        rows = []
        for y in range(0, HEIGHT, 100):
            rows.append(self.root.get_image(0, y, WIDTH, 100, X.ZPixmap, 0xffffffff).data)
        return b''.join(rows)

    def save_picture(self, path):
        pixels = self.picture()
        rows = bytearray()
        for y in range(HEIGHT):
            line = pixels[y * WIDTH * 4:(y + 1) * WIDTH * 4]
            rgb = bytearray(WIDTH * 3)
            rgb[0::3], rgb[1::3], rgb[2::3] = line[2::4], line[1::4], line[0::4]
            rows += b'\0' + rgb
        chunk = lambda kind, data: struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data))
        with open(path, 'wb') as f:
            f.write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', WIDTH, HEIGHT, 8, 2, 0, 0, 0)) +
                    chunk(b'IDAT', zlib.compress(bytes(rows), 6)) + chunk(b'IEND', b''))


class User:
    """What somebody does with the program, at random places and with random numbers."""

    def __init__(self, screen, dice):
        self.s, self.dice = screen, dice

    def at(self, area):
        return self.dice.randint(area[0], area[2]), self.dice.randint(area[1], area[3])

    def pick(self, ctrl=False):
        x, y = self.at(MIDDLE)
        self.s.click(x, y, ctrl=ctrl)
        time.sleep(.35)
        return x, y

    def tool(self, rows=range(23)):
        y = 139 + 34 * self.dice.choice(list(rows))   # the buttons of the tool list
        self.s.click(95, y)
        return y

    def value(self):
        self.s.type(self.dice.choice(VALUES))
        self.s.key('Return')

    def use_a_tool(self):
        x, y = self.pick()
        if self.dice.random() < .35:
            self.pick(ctrl=True)
        tool = self.tool()
        time.sleep(.6)
        if self.dice.random() < .4:
            a, b = self.at(MIDDLE)
            self.s.drag(a, b, a + self.dice.randint(-90, 90), b + self.dice.randint(-90, 90))
        if self.dice.random() < .7:
            self.value()
        self.s.key('Return')
        time.sleep(.6)
        return 'pick %d,%d, tool at %d, a value' % (x, y, tool)

    def sketch(self):
        if self.dice.random() < .5:
            self.pick()
        self.tool(range(3))
        time.sleep(1)
        shapes = self.dice.randint(1, 4)
        for _ in range(shapes):
            self.tool([0] + list(range(2, 15)))
            time.sleep(.3)
            for _ in range(self.dice.randint(2, 4)):
                self.s.click(*self.at(MIDDLE))
                time.sleep(.12)
            if self.dice.random() < .3:
                self.value()
            if self.dice.random() < .6:
                self.s.key('Escape')
        if self.dice.random() < .5:
            self.s.key('z', 'ctrl')
        for _ in range(2):
            self.s.key('Escape')
            time.sleep(.4)
        self.pick()
        self.tool(range(12))
        time.sleep(.5)
        self.value()
        time.sleep(.6)
        return 'a sketch with %d shapes, then a tool' % shapes

    def history(self):
        self.s.click(1420 + self.dice.randint(-90, 90), 652)
        for _ in range(2):
            time.sleep(.3)
            self.s.click(*self.at((1300, 670, 1580, 960)))
        self.value()
        time.sleep(.4)
        self.s.click(*self.at((1300, 850, 1580, 960)))
        time.sleep(.6)
        return 'change a step in the history'

    def undo(self):
        back = self.dice.randint(1, 8)
        forward = self.dice.randint(0, back)
        for key, times in (('z', back), ('y', forward)):
            for _ in range(times):
                self.s.key(key, 'ctrl')
                time.sleep(.2)
        return 'undo %d, redo %d' % (back, forward)

    def menu(self):
        x, row = self.dice.choice((28, 70, 110, 152)), self.dice.randint(0, 14)
        self.s.click(x, 62)
        time.sleep(.4)
        self.s.click(x + 30, 85 + 21 * row)
        time.sleep(.4)
        if self.dice.random() < .5:
            self.s.click(x + 230, 85 + 21 * (row + self.dice.randint(0, 5)))
            time.sleep(.4)
        return 'menu at %d, row %d' % (x, row)

    def anything(self):
        kind = self.dice.choice(('click',) * 5 + ('drag',) * 3 + ('double', 'right', 'turn', 'wheel', 'type') + ('key',) * 3)
        x, y = self.at(self.dice.choice((VIEW, VIEW, VIEW, TOOLS, TOOLS, PANELS, DIALOG, TABS)))
        if kind == 'click':
            self.s.click(x, y, ctrl=self.dice.random() < .2)
        elif kind == 'double':
            self.s.click(x, y), self.s.click(x, y)
        elif kind == 'right':
            self.s.click(x, y, 3)
        elif kind == 'drag' or kind == 'turn':
            self.s.drag(x, y, *self.at(VIEW), button=1 if kind == 'drag' else 3)
        elif kind == 'wheel':
            for _ in range(self.dice.randint(1, 5)):
                self.s.click(x, y, self.dice.choice((4, 5)))
        elif kind == 'type':
            self.value()
        else:
            key = self.dice.choice(KEYS)
            self.s.key(*key)
            return 'key ' + '+'.join(reversed(key))
        return '%s at %d,%d' % (kind, x, y)

    def something(self):
        if self.dice.random() < .55:
            return self.anything()
        return self.dice.choice((self.use_a_tool,) * 3 + (self.sketch,) * 2 + (self.history, self.undo, self.menu))()

    def answers(self, seconds, running):
        """Does the picture still follow the mouse? Slowly: without a graphics card it can
        be down to three frames a second, and a quick drag falls between two of them."""
        until = time.time() + seconds
        while time.time() < until and running():
            before = self.s.picture()
            x, y = self.dice.randint(300, 1000), self.dice.randint(250, 750)
            self.s.drag(x, y, x + 160, y + 60, 3, seconds=2)
            time.sleep(1.5)
            if self.s.picture() != before:
                return True
        return not running()


def session(program, screen, seed, actions, projects, out):
    """One seed: a layout, a project, and a number of actions. Gives back what went wrong."""
    dice = random.Random(seed)
    layout = dice.choice(('classic', 'classic', 'classic', 'modern', 'imtouch'))
    project = dice.choice(projects + [None]) if projects else None
    home = tempfile.mkdtemp(prefix='mzr_clicker_')
    for folder in ('.config/materializr', '.local/share/Materializr/Materializr', 'bin', 'files'):
        os.makedirs(os.path.join(home, folder))
    files, settings = os.path.join(home, 'files'), SETTINGS % layout
    if project:
        start = os.path.join(files, 'start.mzr')
        shutil.copy(project, start)
        settings += 'autoOpenLastProject = true\nlastProjectPath = %s\nsession0_path = %s\nsessionActive = 0\n' % (start, start)
    with open(os.path.join(home, '.config/materializr/settings.cfg'), 'w') as f:
        f.write(settings)
    open(os.path.join(home, '.local/share/Materializr/Materializr/tutorial_seen'), 'w').close()
    # No windows of the system, no browser.
    for name in ('zenity', 'kdialog', 'qarma', 'matedialog', 'xdg-open', 'gio', 'x-www-browser'):
        path = os.path.join(home, 'bin', name)
        with open(path, 'w') as f:
            f.write(FILE_WINDOW % files if name == 'zenity' else '#!/bin/sh\nexit 1\n')
        os.chmod(path, 0o755)
    env = dict(os.environ, HOME=home, DISPLAY=screen.name, PATH=home + '/bin:/usr/bin:/bin',
               XDG_CONFIG_HOME=home + '/.config', XDG_DATA_HOME=home + '/.local/share',
               http_proxy='http://127.0.0.1:9', https_proxy='http://127.0.0.1:9', all_proxy='http://127.0.0.1:9')
    for name in ('DBUS_SESSION_BUS_ADDRESS', 'WAYLAND_DISPLAY'):
        env.pop(name, None)

    log_path = os.path.join(home, 'app.log')
    done, began = [], time.time()
    with open(log_path, 'wb') as log:
        app = subprocess.Popen([program], stdout=log, stderr=log, stdin=subprocess.DEVNULL, env=env, cwd=home,
                               start_new_session=True)
        try:
            running = lambda: app.poll() is None
            time.sleep(5)
            screen.focus()
            user = User(screen, dice)
            if not project:
                screen.click(126, 230)   # New Project on the first screen
                time.sleep(1)
            while len(done) < actions and running():
                done.append(user.something())
                time.sleep(dice.choice((.03, .08, .15)))
            faults = []
            if running():
                for _ in range(4):
                    screen.key('Escape')
                screen.key('s', 'ctrl')
                time.sleep(2.5)
                for _ in range(3):
                    screen.key('Escape')
                if not user.answers(75, running):
                    faults.append('no answer for 75 seconds')
            end = app.poll()
            with open(log_path, errors='replace') as f:
                text = f.read()
            if end:
                faults.append('crash: ' + (signal.Signals(-end).name if end < 0 else 'exit code %d' % end))
            faults += ['fatal: ' + m for m in re.findall(r'Fatal error.*', text)[:1]]
            faults += ['inside: ' + m for m in sorted(set(re.findall(r'\[Recovered\] exception escaped a frame: (.*)', text)))]
            stalls = [float(t) for t in re.findall(r'(?:main loop stalled|held the loop) ([\d.]+)s', text)]
            if max(stalls, default=0) > 20:
                faults.append('stood still for %.0f seconds' % max(stalls))
            if faults:
                base = os.path.join(out, str(seed))
                with open(base + '.txt', 'w') as f:
                    f.write('%s\nlayout %s, project %s\n\nThe last actions:\n%s\n\nThe log:\n%s\n' % (
                        '\n'.join(faults), layout, project, '\n'.join(done[-45:]), text[-7000:]))
                screen.save_picture(base + '.png')
                for saved in glob.glob(home + '/.config/materializr/recovery/autosave*.materializr')[:1]:
                    shutil.copy(saved, base + '.mzr')
        finally:
            try:
                os.killpg(app.pid, signal.SIGKILL)
            except ProcessLookupError:
                pass
            app.wait()
    shutil.rmtree(home, ignore_errors=True)
    print('%d %s %s, %d actions, %.0f s%s' % (seed, layout, os.path.basename(project) if project else 'new project',
          len(done), time.time() - began, ''.join('  ### ' + f for f in faults)), flush=True)
    return len(faults)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('program')
    ap.add_argument('--minutes', type=float, default=10)
    ap.add_argument('--seed', type=int, help='one session again, when --minutes is left out')
    ap.add_argument('--screens', type=int, default=max(1, (os.cpu_count() or 2) // 3))
    ap.add_argument('--actions', type=int, default=60)
    ap.add_argument('--projects', help='a folder with .mzr files to start from')
    ap.add_argument('--out', default='hunt_clicker', help='where the finds go')
    args = ap.parse_args()
    if not shutil.which('Xvfb'):
        sys.exit('needs Xvfb (Ubuntu: apt install xvfb)')
    program = os.path.abspath(args.program)
    projects = sorted(glob.glob(os.path.join(os.path.abspath(args.projects), '*.mzr'))) if args.projects else []
    os.makedirs(args.out, exist_ok=True)
    single = args.seed is not None and '--minutes' not in ' '.join(sys.argv)
    first = args.seed if args.seed is not None else random.randrange(10 ** 8)
    until, children = time.time() + args.minutes * 60, []
    for n in range(1 if single else args.screens):
        pid = os.fork()
        if pid:
            children.append(pid)
            continue
        screen, found = Screen(140 + n), 0
        try:
            seed = first + n
            while True:
                found += session(program, screen, seed, args.actions, projects, args.out)
                seed += args.screens
                if single or time.time() > until:
                    break
        except KeyboardInterrupt:
            pass
        finally:
            screen.close()
        os._exit(1 if found else 0)
    bad = sum(os.waitstatus_to_exitcode(os.waitpid(pid, 0)[1]) != 0 for pid in children)
    print('finds are in %s' % args.out if bad else 'nothing found')
    sys.exit(1 if bad else 0)


if __name__ == '__main__':
    main()
