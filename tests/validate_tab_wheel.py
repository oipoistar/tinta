"""Exercise the draggable part of the strip in a portable Release window (#361)."""
import ctypes as c
from ctypes import wintypes as w
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import time

from validate_print_header import ROOT, USER, hit, owned_window, title


class CopyData(c.Structure):
    _fields_ = [("kind", c.c_size_t), ("size", w.DWORD), ("data", c.c_void_p)]


def wait_tab(proc, name):
    until = time.monotonic() + 5
    while proc.poll() is None and time.monotonic() < until:
        hwnd = owned_window("Tinta", proc)
        if hwnd and name in title(hwnd):
            return hwnd
        time.sleep(.04)
    raise RuntimeError(f"Tab {name} did not become active")


def run(folder, binary):
    if any(USER.FindWindowW(kind, None) for kind in ("Tinta", "TintaReadOnly")):
        raise RuntimeError("Close Tinta before running this check.")
    exe = folder / "tinta.exe"
    shutil.copyfile(binary, exe)
    for name in ("first.md", "second.md"):
        shutil.copyfile(ROOT / "tests/fixtures/reader-options-360-365.md", folder / name)
    (folder / "settings.ini").write_text(
        "[Settings]\nhasAskedFileAssociation=1\ncheckUpdates=0\nopenInTabs=0\n"
        "reopenTabs=0\nlanguage=en\nwindowWidth=1050\nwindowHeight=780\n",
        encoding="ascii",
    )
    proc = subprocess.Popen([exe, "first.md"], cwd=folder, env=dict(os.environ, LOCALAPPDATA=str(folder)))
    try:
        hwnd = wait_tab(proc, "first.md")
        # Use the same path handoff as a second launch, addressed only to this process.
        path = c.create_string_buffer(str(folder / "second.md").encode("utf-8"))
        msg = CopyData(1, c.sizeof(path), c.addressof(path))
        assert USER.SendMessageW(hwnd, 0x4A, 0, c.addressof(msg))
        wait_tab(proc, "second.md")
        scale = USER.GetDpiForWindow(hwnd) / 96
        point = w.POINT(round(650 * scale), round(18 * scale))
        assert hit(hwnd, point.x, point.y) == 2, "blank space must still return HTCAPTION"
        assert USER.ClientToScreen(hwnd, c.byref(point))
        pos = (point.x & 65535) | ((point.y & 65535) << 16)
        for delta, name in [(120, "first.md"), (-120, "second.md")]:
            assert USER.PostMessageW(hwnd, 0x2A3, 0, 0)  # WM_MOUSELEAVE as the pointer enters the caption
            assert USER.PostMessageW(hwnd, 0x20A, (delta & 65535) << 16, pos)
            wait_tab(proc, name)
        print("Draggable empty strip switched tabs in both directions.")
    finally:
        if proc.poll() is None:
            hwnd = owned_window("Tinta", proc)
            if hwnd:
                USER.PostMessageW(hwnd, 0x10, 0, 0)
            proc.wait(timeout=10)


if __name__ == "__main__":
    USER.SetProcessDpiAwarenessContext(c.c_void_p(-4))
    with tempfile.TemporaryDirectory(dir=ROOT / "build") as directory:
        run(Path(directory), ROOT / "build/Release/tinta.exe")
