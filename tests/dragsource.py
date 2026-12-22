"""A small window that offers files as a file manager does. Used by window.py.

python3 tests/dragsource.py X Y FILE...  shows it at X, Y and prints how each drag ended.
"""

import sys

import gi

gi.require_version("Gtk", "3.0")
gi.require_version("Gdk", "3.0")
from gi.repository import Gdk, Gio, Gtk  # noqa: E402

x, y = int(sys.argv[1]), int(sys.argv[2])
uris = [Gio.File.new_for_path(p).get_uri() for p in sys.argv[3:]]
window = Gtk.Window(type=Gtk.WindowType.POPUP)
box = Gtk.EventBox()
box.set_size_request(60, 40)
window.add(box)
actions = Gdk.DragAction.COPY | Gdk.DragAction.MOVE | Gdk.DragAction.LINK
# Plain text comes first, as some file managers offer it: the files must win.
targets = [Gtk.TargetEntry.new(t, 0, i) for i, t in enumerate(("text/plain", "UTF8_STRING", "text/uri-list"))]
box.drag_source_set(Gdk.ModifierType.BUTTON1_MASK, targets, actions)


def get(_box, _context, data, info, _time):
    if info == 2:
        data.set_uris(uris)
    else:
        data.set_text("dropped as text", -1)


box.connect("drag-data-get", get)
box.connect("drag-data-delete", lambda *_: print("delete asked", flush=True))
box.connect("drag-end", lambda _b, context: print("ended", context.get_selected_action().value_nicks, flush=True))
window.move(x, y)
window.show_all()
print("ready", flush=True)
Gtk.main()
