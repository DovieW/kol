"""Exercise only a disposable Kol instance on a Plasma Wayland session."""
import os
import subprocess
import sys
import tempfile
import time

import dbus

ITEM = "org.kde.StatusNotifierItem"
PROPS = "org.freedesktop.DBus.Properties"


def wait(condition):
    deadline = time.monotonic() + 6
    while time.monotonic() < deadline:
        result = condition()
        if result:
            return result
        time.sleep(0.05)
    raise RuntimeError("Timed out waiting for " + condition.__name__)


def check(app):
    bus = dbus.SessionBus()
    watcher = bus.get_object("org.kde.StatusNotifierWatcher", "/StatusNotifierWatcher")
    daemon = bus.get_object("org.freedesktop.DBus", "/org/freedesktop/DBus")

    def find_item():
        items = watcher.Get("org.kde.StatusNotifierWatcher", "RegisteredStatusNotifierItems", dbus_interface=PROPS)
        for entry in items:
            dest, _, path = entry.partition("/")
            try:
                if daemon.GetConnectionUnixProcessID(dest) == app.pid:
                    return bus.get_object(dest, "/" + path)
            except dbus.DBusException:
                continue

    def window():
        return subprocess.run(["pgrep", "-P", str(app.pid), "-x", "kol-window"], capture_output=True).stdout

    item = wait(find_item)
    assert not item.Get(ITEM, "ItemIsMenu", dbus_interface=PROPS)
    path = item.Get(ITEM, "Menu", dbus_interface=PROPS)
    menu = dbus.Interface(bus.get_object(item.bus_name, path), "com.canonical.dbusmenu")
    menu.AboutToShow(0)
    rows = menu.GetLayout(0, 1, ["label"])[1][2]
    actions = {str(row[1].get("label", "")).replace("&", ""): row[0] for row in rows}
    assert {"Show Kol", "Start dictation", "Quit Kol"} <= actions.keys()
    assert not window()
    item.Activate(0, 0, dbus_interface=ITEM)
    first = wait(window)
    assert len(first.splitlines()) == 1
    item.Activate(0, 0, dbus_interface=ITEM)
    assert window() == first
    menu.Event(actions["Quit Kol"], "clicked", dbus.Int32(0, variant_level=1), 0)
    assert app.wait(timeout=6) == 0


if __name__ == "__main__":
    if not os.getenv("WAYLAND_DISPLAY") or "KDE" not in os.getenv("XDG_CURRENT_DESKTOP", "").split(":"):
        sys.exit("Run in a Plasma Wayland session.")
    with tempfile.TemporaryDirectory() as profile:
        env = dict(os.environ, KOL_HOME=profile, DESKTOP_MODS_BIN="/nonexistent")
        with subprocess.Popen([sys.argv[1], "desktop", "--tray"], env=env) as app:
            try:
                check(app)
            finally:
                if app.poll() is None:
                    app.terminate()
    print("Plasma tray smoke passed")
