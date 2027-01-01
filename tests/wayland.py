"""Run real GTK Wayland input in Weston nested on our private X server."""

import re
import subprocess as sp
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "bench"))
from display import HERE, focus, session, sleep, sync
from stc import APP

root = HERE.parent / ".local/root/usr"
lib = root / "lib/x86_64-linux-gnu"
with session() as v:
    home = Path(v.env["HOME"])
    socket = "stc-wayland"
    env = dict(
        v.env,
        LD_LIBRARY_PATH=f"{lib}:{lib}/weston",
        WESTON_MODULE_MAP=f"x11-backend.so={lib}/libweston-13/x11-backend.so;kiosk-shell.so={lib}/weston/kiosk-shell.so",
    )
    server = sp.Popen(
        [
            root / "bin/weston",
            "-B",
            "x11",
            "--renderer=pixman",
            "--shell=kiosk-shell.so",
            "--no-config",
            "--idle-time=0",
            f"--socket={socket}",
            "--width=800",
            "--height=600",
        ],
        env=env,
    )
    try:
        sleep(0.6)
        tree = sp.check_output(["xwininfo", "-root", "-tree"], env=v.env, text=True)
        match = re.search(r'(0x[0-9a-f]+) "Weston Compositor', tree)
        assert match, tree
        focus(v.d, int(match.group(1), 16), 1, 0)
        sync(v.d, 0)
        source = home / "test.py"
        original = "value = 1\nvalue = 2\n# café\n".encode()
        source.write_bytes(original)
        client = dict(
            v.env,
            GDK_BACKEND="wayland",
            WAYLAND_DISPLAY=socket,
            STC_TRACE="1",
            SHELL="/bin/bash",
            STC_CONFIG_DIR=str(home / "config"),
            STC_STATE_DIR=str(home / "state"),
        )
        del client["DISPLAY"]
        other = home / "card.py"
        other.write_text("def area(radius):\n    return radius\n\n\nprint(area(2))\n")
        # The dock matches the window to the launcher by this name.
        with (home / "protocol").open("w") as log:
            named = sp.Popen([APP, "--new-instance", source], env=dict(client, WAYLAND_DEBUG="1", STC_STATE_DIR=str(home / "other")), stderr=log)
            sleep(1.2)
            named.terminate()
            named.wait(timeout=10)
        found = re.search(r'set_app_id\("([^"]*)"\)', (home / "protocol").read_text())
        desktop = HERE.parent / "data/io.github.stc.Editor.desktop.in"
        assert found and found[1] == "io.github.stc.Editor" == desktop.name.removesuffix(".desktop.in"), found
        assert "StartupWMClass=io.github.stc.Editor\n" in desktop.read_text()
        print("Wayland application name passed")
        trace = home / "trace"
        with trace.open("w") as log:
            p = sp.Popen([APP, other, source], env=client, stderr=log)
        try:
            sleep(0.9)
            for keys in [
                ("Control_L", "d"),
                ("Control_L", "d"),
                ("x",),
                ("Control_L", "s"),
            ]:
                v.key(*keys)
                sleep(0.13)
            sleep(0.3)
            assert source.read_bytes() == original.replace(b"value", b"x")
            print("Wayland edit and save passed")
            # The palette's shadow falls outside its own window: closing the palette or
            # filtering it to fewer rows must leave nothing of it on the text.
            box = (241, 0, 559, 570)  # Beside the side bar and its processor monitor.
            sleep(0.4)
            plain = v.pixels(box)
            dark = lambda now: sum(a != b for a, b in zip(plain[::4], now[::4]))  # noqa: E731
            v.key("Control_L", "Shift_L", "p")
            sleep(0.4)
            assert dark(v.pixels(box)) > 50000, "the palette did not open"
            for key in "zoom":
                v.key(key)
                sleep(0.05)
            sleep(0.3)
            few = v.pixels(box)
            low = 559 * 4 * 420  # Below the rows left, where the long list's shadow was.
            left = sum(a != b for a, b in zip(plain[low:], few[low:]))
            assert not left, f"{left} bytes of the long list's shadow left"
            v.key("Escape")
            sleep(0.4)
            left = dark(v.pixels(box))
            assert left < 60, f"{left} pixels of the palette left"  # The caret may differ.
            print("Wayland palette leaves no shadow")
            # The card over a name has a shadow too.
            v.key("Control_L", "Prior")
            v.key("Control_L", "End")
            for key in ("Up", *["Right"] * 8):
                v.key(key)
            sleep(0.6)
            plain = v.pixels(box)
            v.key("Control_L", "k")
            v.key("Control_L", "i")
            sleep(0.5)
            assert dark(v.pixels(box)) > 3000, "no card"
            v.key("Escape")
            sleep(0.4)
            left = dark(v.pixels(box))
            assert left < 60, f"{left} pixels of the card left"
            print("Wayland card leaves no shadow")
            # The card of a completion is beside the list, level with its top.
            v.key("Control_L", "End")
            for key in "are":
                v.key(key)
                sleep(0.05)
            sleep(0.7)
            if len(sys.argv) > 1:
                v.shot(sys.argv[1] + "/list.png")
            found = re.findall(r"detail place list=(-?\d+),(-?\d+) width=(\d+) card=(-?\d+),(-?\d+)", trace.read_text())
            assert found, trace.read_text()[-1500:]
            x, y, width, card_x, card_y = map(int, found[-1])
            assert x > 241 and y > 75 and card_y == y and (card_x == x + width + 4 or card_x < x), found[-1]
            v.key("Escape")
            v.click(int(re.findall(r"bar item syntax at x=(\d+)", trace.read_text())[-1]), 587)
            sleep(0.4)
            if len(sys.argv) > 1:
                v.shot(sys.argv[1] + "/menu.png")
            now = v.pixels((79, 380, 150, 180))
            assert "syntax menu" in trace.read_text() and any(now[i] > 200 for i in range(0, len(now), 4)), "no menu"
            v.key("Escape")
            print("Wayland completion card and syntax menu in place")
            # A terminal below the text takes the keys.
            sleep(0.4)  # The menu closes first.
            v.key("Control_L", "grave")
            for _ in range(60):
                if "terminal started" in trace.read_text():
                    break
                sleep(0.05)
            sleep(0.4)
            for key in ("m", "k", "d", "i", "r", "space", "m", "a", "d", "e", "Return"):
                v.key(key)
                sleep(0.03)
            sleep(0.4)
            if len(sys.argv) > 1:
                v.shot(sys.argv[1] + "/terminal.png")
            assert (home / "made").is_dir(), trace.read_text()[-800:]
            print("Wayland terminal passed")
        finally:
            p.terminate()
            p.wait()
    finally:
        server.terminate()
        server.wait()
