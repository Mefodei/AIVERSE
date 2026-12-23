"""Opt-in desktop checks. Only the disposable hosted Windows runner may move its pointer."""
import ctypes as c
from ctypes import wintypes as w
import os
import time

# Read-only probe. No dispatchEvent, synthesized DOM input or direct document edits.
WIDGETS = """
if(args.action === 'physical') {
  const rows = [...document.querySelectorAll('.hier__row[data-id]')];
  return { width: innerWidth, height: innerHeight,
    drag: document.documentElement.dataset.referenceDrag || '',
    rename: !!document.querySelector('input.hier__name:focus'),
    names: rows.map(row=>row.querySelector('span.hier__name')?.textContent || ''),
    rows: rows.map(row=>{
      const r = row.getBoundingClientRect();
      const x = r.x + r.width * .42, y = r.y + r.height * .5;
      const hit = document.elementFromPoint(x,y);
      return { x,y,h:r.height, clear: !!hit && row.contains(hit) && !hit.closest('button,input'),
        focused: row.matches(':focus'), selected: row.getAttribute('aria-selected')==='true',
        after: row.classList.contains('is-drop-after') };
    }) };
}
"""


def allowed():
    return (os.name == 'nt' and os.environ.get('RUNNER_ENVIRONMENT') == 'github-hosted'
            and os.environ.get('RUNNER_OS') == 'Windows' and os.environ.get('GITHUB_ACTIONS') == 'true')


class Gui(c.Structure):
    _fields_ = [('size', w.DWORD), ('flags', w.DWORD)] + [
        (field, w.HWND) for field in ('active', 'focus', 'capture', 'menu', 'move', 'caret')
    ] + [('rect', w.RECT)]


class Mouse(c.Structure):
    _fields_ = [('x', w.LONG), ('y', w.LONG), ('data', w.DWORD), ('flags', w.DWORD),
                ('time', w.DWORD), ('extra', c.c_size_t)]


class Key(c.Structure):
    _fields_ = [('vk', w.WORD), ('scan', w.WORD), ('flags', w.DWORD),
                ('time', w.DWORD), ('extra', c.c_size_t)]


class Payload(c.Union):
    _fields_ = [('mouse', Mouse), ('key', Key)]


class Input(c.Structure):
    _fields_ = [('kind', w.DWORD), ('payload', Payload)]


def island(width, height, portrait):
    # iPhone 15, landscape rotates (x, y) into (y, 393-x).
    assert min(width, height) >= 60 and (height > width) == portrait
    assert abs(max(width, height) / min(width, height) - 852 / 393) < .07
    return ((width // 2, round(height * 29.5 / 852)) if portrait
            else (round(width * 29.5 / 852), height // 2))


def row_point(state, index, width, height, below=False):
    row = state['rows'][index]
    assert row['clear'] and row['h'] > 8
    assert abs(width / state['width'] - height / state['height']) < .02
    return (round(row['x'] * width / state['width']),
            round((row['y'] + (.25 * row['h'] if below else 0)) * height / state['height']))


class Desktop:
    def __init__(self, process, until, *, require_focus=True):
        if not allowed() or not __debug__:
            raise RuntimeError('Test requires a disposable interactive hosted Windows desktop')
        self.process, self.until = process, until
        self.api = u = c.WinDLL('user32', use_last_error=True)
        for name, result, *args in [
            ('SetThreadDpiAwarenessContext', c.c_void_p, c.c_void_p),
            ('FindWindowExW', w.HWND, w.HWND, w.HWND, w.LPCWSTR, w.LPCWSTR),
            ('GetWindowThreadProcessId', w.DWORD, w.HWND, c.POINTER(w.DWORD)),
            ('ShowWindow', w.BOOL, w.HWND, c.c_int), ('GetForegroundWindow', w.HWND), ('SetForegroundWindow', w.BOOL, w.HWND),
            ('IsWindowVisible', w.BOOL, w.HWND), ('GetAncestor', w.HWND, w.HWND, w.UINT),
            ('WindowFromPoint', w.HWND, w.POINT),
            ('GetClientRect', w.BOOL, w.HWND, c.POINTER(w.RECT)),
            ('ClientToScreen', w.BOOL, w.HWND, c.POINTER(w.POINT)),
            ('SetCursorPos', w.BOOL, c.c_int, c.c_int),
            ('GetGUIThreadInfo', w.BOOL, w.DWORD, c.POINTER(Gui)),
            ('SendInput', w.UINT, w.UINT, c.POINTER(Input), c.c_int),
            ('GetDC', w.HDC, w.HWND), ('ReleaseDC', c.c_int, w.HWND, w.HDC),
            ('GetWindowLongW', w.LONG, w.HWND, c.c_int), ('MapVirtualKeyW', w.UINT, w.UINT, w.UINT)
        ]:
            fn = getattr(u, name)
            fn.restype, fn.argtypes = result, args
        assert u.SetThreadDpiAwarenessContext(-4)
        self.root = next(h for h in self.windows(None, 'AiverseStudioWindow') if self.ours(h))
        u.ShowWindow(self.root, 3)  # Keep both panels inside the CI desktop.
        if not require_focus:  # Widget-only scenarios need panel space, never desktop input.
            return
        def foreground():
            if u.GetForegroundWindow() != self.root:
                u.SetForegroundWindow(self.root)
            return u.GetForegroundWindow() == self.root
        # The window activates only after the first software-rendered Scene frame, 45-85 s on a hosted machine.
        until(foreground, 'Studio foreground', 200)
        self.guard()

    def windows(self, parent, kind):
        previous = None
        while True:
            previous = self.api.FindWindowExW(parent, previous, kind, None)
            if not previous:
                return
            if self.api.IsWindowVisible(previous):
                yield previous

    def ours(self, hwnd):
        pid = w.DWORD()
        self.api.GetWindowThreadProcessId(hwnd, c.byref(pid))
        return self.process.poll() is None and pid.value == self.process.pid

    def guard(self):
        if not self.ours(self.root) or self.api.GetForegroundWindow() != self.root:
            raise RuntimeError('Studio lost foreground or exited, refusing desktop input')

    def size(self, hwnd):
        rect = w.RECT()
        assert self.api.GetClientRect(hwnd, c.byref(rect))
        return rect.right, rect.bottom

    def screen(self, hwnd, xy):
        self.guard()
        point = w.POINT(*xy)
        assert self.api.ClientToScreen(hwnd, c.byref(point))
        assert self.api.GetAncestor(self.api.WindowFromPoint(point), 2) == self.root
        return point

    def move(self, hwnd, xy):
        p = self.screen(hwnd, xy)
        assert self.api.SetCursorPos(p.x, p.y)

    def send(self, *inputs):
        events = (Input * len(inputs))(*inputs)
        assert self.api.SendInput(len(events), events, c.sizeof(Input)) == len(events)

    def mouse(self, hwnd, start, end=None, held=None):
        self.move(hwnd, start)
        self.guard()
        self.send(Input(0, Payload(mouse=Mouse(flags=2))))
        try:
            if end:
                for i in range(1, 13):
                    self.move(hwnd, tuple(round(a+(b-a)*i/12) for a,b in zip(start,end)))
                    time.sleep(.025)
            if held:
                held()
        finally:
            self.send(Input(0, Payload(mouse=Mouse(flags=4))))

    def wheel_up(self, xy):
        self.move(self.root, xy)
        self.guard()
        self.send(Input(0, Payload(mouse=Mouse(data=120, flags=0x0800))))

    def keystroke(self, code, up):
        # A real keyboard reports its scan code in WM_KEYDOWN lParam. Chromium (WebView2) derives
        # KeyboardEvent.code from it, and InputFlow panel bindings match code ("F2"), so a VK-only
        # SendInput reaches the page with an empty code and no binding fires. MAPVK_VK_TO_VSC_EX
        # returns 0xE0xx for extended keys (arrows), which also need KEYEVENTF_EXTENDEDKEY.
        scan = self.api.MapVirtualKeyW(code, 4)
        assert scan & 0xFF, f'no scan code for virtual key {code:#x}'
        flags = (1 if scan >> 8 in (0xE0, 0xE1) else 0) | (2 if up else 0)
        return Input(1, Payload(key=Key(vk=code, scan=scan & 0xFF, flags=flags)))

    def key(self, code):
        self.guard()
        assert code in (0x71, 0x1B, 0x27, 0x26, 0xBB, 0x09)
        self.send(self.keystroke(code, False), self.keystroke(code, True))

    def hierarchy(self, call, *, select_only=False):
        call('editor_ui', panel='hierarchy')

        def read():
            return call('reviewer_controls', action='physical')

        def ready():
            s = read()
            return s if len(s['rows']) == 5 and all(r['clear'] for r in s['rows'][:2]) else None

        def point(s, i, below=False):
            return row_point(s, i, *self.size(self.root), below)

        state = self.until(ready, 'five Road Circuit entities')
        before = state['names']
        assert before[0] and before[1] and before[0] != before[1]
        self.mouse(self.root, point(state, 0))
        self.until(lambda: (r := read()['rows'][0])['selected'] and r['focused'], 'physical click')
        if select_only:
            return
        self.key(0x71)
        self.until(lambda: read()['rename'], 'InputFlow F2 rename')
        self.key(0x1B)
        self.until(lambda: not read()['rename'], 'Escape cancels rename')
        assert self.until(ready, 'rename closed')['names'] == before

        def marker():
            self.until(lambda: (s := read())['drag'] == 'hierarchy' and s['rows'][1]['after'],
                       'captured InputFlow drag and insertion marker')

        for expected in ([before[1], before[0], *before[2:]], before):
            state = self.until(ready, 'editable hierarchy')
            self.mouse(self.root, point(state, 0), point(state, 1, True), marker)
            self.until(lambda: (s := read())['names'] == expected and not s['drag'], 'reorder and release')
        print('PASS physical select, F2, Escape, drag reorder and reverse', flush=True)

    def game(self, portrait):
        u = self.api

        def surface():
            for child in self.windows(self.root, 'AiverseStudioSurface'):
                for layer in self.windows(child, 'STATIC'):
                    style = u.GetWindowLongW(layer, -20)
                    width, height = self.size(child)
                    if ((style & 0x08080020) == 0x08080020 and (height > width) == portrait
                            and self.size(layer) == (width, height)):
                        return child
            return None

        game = self.until(surface, 'visible Game mask in requested orientation')
        width, height = self.size(game)
        start = island(width, height, portrait)
        end = (width//2, height//2)
        assert u.WindowFromPoint(self.screen(game, start)) == game
        assert u.WindowFromPoint(self.screen(game, end)) == game
        get_pixel = c.WinDLL('gdi32').GetPixel
        get_pixel.restype, get_pixel.argtypes = w.DWORD, (w.HDC, c.c_int, c.c_int)

        def mask_visible():
            a = self.screen(game, start)
            b = self.screen(game, (1, 1))
            dc = u.GetDC(None)
            assert dc
            try:
                return get_pixel(dc, a.x, a.y) == 0 and get_pixel(dc, b.x, b.y) == 0x0e0c0c
            finally:
                u.ReleaseDC(None, dc)

        self.until(mask_visible, 'composited black camera island and opaque bezel')

        def capture():
            gui = Gui(size=c.sizeof(Gui))
            assert u.GetGUIThreadInfo(0, c.byref(gui))
            return gui.capture if gui.focus == game else -1

        self.mouse(game, start, end, lambda: self.until(lambda: capture() == game, 'Game captured drag'))
        self.until(lambda: not capture(), 'Game released drag')
        print('PASS physical Game overlay, focus and capture', 'portrait' if portrait else 'landscape', flush=True)
