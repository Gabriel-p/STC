"""Private Xvfb session and external input/pixel probes for Linux."""

import ctypes as c
import os
import secrets
import shutil
import subprocess as sp
import tempfile
import time
from contextlib import contextmanager
from pathlib import Path

from PIL import Image

HERE = Path(__file__).resolve().parent
WORK = HERE / ".work"
clock = time.perf_counter
sleep = time.sleep
X = c.CDLL("libX11.so.6")
T = c.CDLL("libXtst.so.6")
P, W, I = c.c_void_p, c.c_ulong, c.c_int


def bind(lib, name, result, *args):
    func = getattr(lib, name)
    func.restype, func.argtypes = result, args
    return func


connect = bind(X, "XOpenDisplay", P, c.c_char_p)
root = bind(X, "XDefaultRootWindow", W, P)
keycode = bind(X, "XKeysymToKeycode", I, P, W)
symbol = bind(X, "XStringToKeysym", W, c.c_char_p)
press = bind(T, "XTestFakeKeyEvent", I, P, I, I, W)
motion = bind(T, "XTestFakeMotionEvent", I, P, I, I, I, W)
button = bind(T, "XTestFakeButtonEvent", I, P, I, I, W)
sync = bind(X, "XSync", I, P, I)
close = bind(X, "XCloseDisplay", I, P)
focus = bind(X, "XSetInputFocus", I, P, W, I, W)
resize = bind(X, "XResizeWindow", I, P, W, c.c_uint, c.c_uint)


class XImage(c.Structure):
    _fields_ = [(k, I) for k in ("width", "height", "offset", "format")] + [("data", P)]


capture = bind(X, "XGetImage", c.POINTER(XImage), P, W, I, I, I, I, W, I)
destroy = bind(X, "XDestroyImage", I, c.POINTER(XImage))


class Display:
    def __init__(self, env):
        self.env = env
        self.d = connect(env["DISPLAY"].encode())
        if not self.d:
            raise RuntimeError("Could not open private X server")
        self.root = root(self.d)
        self.codes = {}

    def pixels(self, box):
        x, y, w, h = box
        img = capture(self.d, self.root, x, y, w, h, -1, 2)
        try:
            return c.string_at(img.contents.data, w * h * 4)
        finally:
            destroy(img)

    def shot(self, path):
        img = self.pixels((0, 0, 1280, 800))
        Image.frombytes("RGB", (1280, 800), img, "raw", "BGRX").save(path)

    def move(self, x, y):
        motion(self.d, -1, int(x), int(y), 0)
        sync(self.d, 0)

    def click(self, x, y, which=1):
        motion(self.d, -1, int(x), int(y), 0)
        sync(self.d, 0)
        button(self.d, which, 1, 0)
        button(self.d, which, 0, 0)
        sync(self.d, 0)

    def key(self, *keys):
        for k in keys:
            if k not in self.codes:
                self.codes[k] = keycode(self.d, symbol(k.encode()))
                if not self.codes[k]:
                    raise ValueError(k)
        for k in keys:
            press(self.d, self.codes[k], 1, 0)
        for k in reversed(keys):
            press(self.d, self.codes[k], 0, 0)
        sync(self.d, 0)


@contextmanager
def session():
    WORK.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=WORK) as tmp:
        home = Path(tmp)
        auth = home / "auth"
        auth.touch(mode=0o600)
        display = f":{secrets.randbelow(20000) + 1000}"
        env = {k: os.environ[k] for k in ("PATH", "LANG", "USER") if k in os.environ}
        # Tools installed for the user, such as ty and Ruff, would start in every
        # Python file and change what is shown and measured.
        own = os.path.expanduser("~/.local/bin")
        env["PATH"] = ":".join(d for d in env.get("PATH", "/usr/bin:/bin").split(":") if d != own)
        env.update(
            HOME=tmp,
            DISPLAY=display,
            XAUTHORITY=str(auth),
            GDK_BACKEND="x11",
            XDG_RUNTIME_DIR=tmp,
            TMPDIR=tmp,
            NO_AT_BRIDGE="1",
            GDK_SCALE="1",
            DBUS_SESSION_BUS_ADDRESS="disabled:",
        )
        cookie = secrets.token_bytes(16)
        bind(X, "XSetAuthorization", None, c.c_char_p, I, c.c_char_p, I)(
            b"MIT-MAGIC-COOKIE-1", 18, cookie, 16
        )
        sp.run(
            ["xauth", "-f", auth, "add", display, ".", cookie.hex()],
            check=True,
            env=env,
        )
        binary = shutil.which("Xvfb") or HERE / ".tools/usr/bin/Xvfb"
        server = sp.Popen(
            [
                binary,
                display,
                "-screen",
                "0",
                "1280x800x24",
                "-dpi",
                "96",
                "-nolisten",
                "tcp",
                "-auth",
                auth,
            ],
            env=env,
            stderr=sp.DEVNULL,
        )
        try:
            for _ in range(150):
                if server.poll() is not None:
                    raise RuntimeError("Xvfb failed to start")
                if Path(f"/tmp/.X11-unix/X{display[1:]}").exists():
                    break
                sleep(0.01)
            else:
                raise TimeoutError("Xvfb startup")
            view = Display(env)
            try:
                yield view
            finally:
                close(view.d)
        finally:
            server.terminate()
            server.wait(timeout=5)


query = bind(
    X,
    "XQueryTree",
    I,
    P,
    W,
    c.POINTER(W),
    c.POINTER(W),
    c.POINTER(c.POINTER(W)),
    c.POINTER(c.c_uint),
)
fetch = bind(X, "XFetchName", I, P, W, c.POINTER(c.c_char_p))
free = bind(X, "XFree", I, P)


def titles(view):
    """Names of the top-level windows."""
    children = c.POINTER(W)()
    count = c.c_uint()
    a, b = W(), W()
    query(view.d, view.root, c.byref(a), c.byref(b), c.byref(children), c.byref(count))
    names = []
    try:
        for i in range(count.value):
            name = c.c_char_p()
            if fetch(view.d, children[i], c.byref(name)):
                try:
                    names.append(name.value.decode(errors="replace"))
                finally:
                    free(name)
    finally:
        if children:
            free(children)
    return names


def wait_window(view, title, timeout=6):
    deadline = clock() + timeout
    while clock() < deadline:
        children = c.POINTER(W)()
        count = c.c_uint()
        a, b = W(), W()
        query(
            view.d, view.root, c.byref(a), c.byref(b), c.byref(children), c.byref(count)
        )
        try:
            for i in range(count.value):
                name = c.c_char_p()
                if fetch(view.d, children[i], c.byref(name)):
                    try:
                        if title.encode() in name.value:
                            refused.clear()
                            focus(view.d, children[i], 1, 0)
                            sync(view.d, 0)
                            if not refused:
                                return children[i]
                    finally:
                        free(name)
        finally:
            if children:
                free(children)
        sleep(0.001)
    raise TimeoutError(title)


# Windows may disappear between XQueryTree and XFetchName.
class XErrorEvent(c.Structure):
    _fields_ = [
        ("type", I),
        ("display", P),
        ("resource", W),
        ("serial", W),
        ("error", c.c_ubyte),
        ("request", c.c_ubyte),
    ]


handler_type = c.CFUNCTYPE(I, P, c.POINTER(XErrorEvent))


refused = []  # The windows that did not take the focus.


@handler_type
def handle_xerror(display, event):
    if event.contents.error == 3 and event.contents.request == 20:
        return 0
    # A window that has its title but is not on the screen yet, or is gone again, cannot have the focus.
    if event.contents.error in (3, 8) and event.contents.request == 42:
        refused.append(event.contents.resource)
        return 0
    return previous_handler(display, event)


previous_handler = handler_type(bind(X, "XSetErrorHandler", P, P)(handle_xerror))
