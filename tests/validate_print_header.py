"""Hit-test the real Print / PDF header on Windows (#355). No print job is sent."""
import ctypes as c
from ctypes import wintypes as w
from pathlib import Path
import shutil
import subprocess
import tempfile
import time

from validate_read_only import ROOT, USER, key, owned_window, title

USER.GetClientRect.argtypes = [w.HWND, c.POINTER(w.RECT)]
USER.ClientToScreen.argtypes = [w.HWND, c.POINTER(w.POINT)]
USER.SendMessageW.argtypes = [w.HWND, w.UINT, w.WPARAM, w.LPARAM]
USER.SendMessageW.restype = w.LPARAM
USER.GetDpiForWindow.argtypes = [w.HWND]


def hit(hwnd, x, y):
    p = w.POINT(round(x), round(y))
    if not USER.ClientToScreen(hwnd, c.byref(p)):
        raise c.WinError(c.get_last_error())
    return USER.SendMessageW(hwnd, 0x84, 0, (p.x & 65535) | (p.y << 16))  # WM_NCHITTEST


def verify(hwnd):
    rect = w.RECT()
    USER.GetClientRect(hwnd, c.byref(rect))
    scale = USER.GetDpiForWindow(hwnd) / 96
    width = rect.right / scale
    # The six buttons drawn by renderPrintPreview, in logical pixels.
    centers = [56, 128, 200, 272, width - 164, width - 68]
    before = [hit(hwnd, x * scale, 26 * scale) for x in centers]
    assert before[-1] == 9, before  # HTMAXBUTTON over the last label
    border = hit(hwnd, rect.right // 2, 1)
    # F10, New -> Open -> Save As -> Print (Save is disabled in the reader).
    for vk in (0x79, 0x24, 0x28, 0x28, 0x28, 0x0D):
        key(hwnd, vk)
    rows = [[hit(hwnd, x * scale, y * scale) for x in centers] for y in (15, 26, 37)]
    print("reader", before, "preview", rows, "border", border, flush=True)
    assert all(v == 1 for row in rows for v in row), rows  # HTCLIENT
    assert hit(hwnd, rect.right // 2, 1) == border
    key(hwnd, 27)
    assert [hit(hwnd, x * scale, 26 * scale) for x in centers] == before


def run(folder, binary):
    if any(USER.FindWindowW(kind, None) for kind in ("Tinta", "TintaReadOnly")):
        raise RuntimeError("Close Tinta before running this check.")
    exe = folder / "tinta.exe"
    doc = folder / "preview.md"
    shutil.copyfile(binary, exe)
    shutil.copyfile(ROOT / "tests/fixtures/print-preview-unsaved.md", doc)
    (folder / "settings.ini").write_text(
        "[Settings]\nhasAskedFileAssociation=1\ncheckUpdates=0\nopenInTabs=0\n"
        "reopenTabs=0\nlanguage=en\nwindowWidth=1000\nwindowHeight=780\n",
        encoding="ascii",
    )
    proc = subprocess.Popen([str(exe), doc.name], cwd=folder)
    try:
        until = time.monotonic() + 10
        while proc.poll() is None and time.monotonic() < until:
            hwnd = owned_window("Tinta", proc)
            if hwnd and doc.name in title(hwnd):
                time.sleep(0.3)
                verify(hwnd)
                return
            time.sleep(0.05)
        raise RuntimeError("Preview test window did not open")
    finally:
        if proc.poll() is None:
            hwnd = owned_window("Tinta", proc)
            if hwnd:
                USER.PostMessageW(hwnd, 0x10, 0, 0)  # WM_CLOSE
            try:
                proc.wait(timeout=5)
            except subprocess.TimeoutExpired:
                proc.terminate()
                proc.wait(timeout=5)


if __name__ == "__main__":
    USER.SetProcessDpiAwarenessContext(c.c_void_p(-4))  # per-monitor DPI
    with tempfile.TemporaryDirectory(dir=ROOT / "build") as directory:
        run(Path(directory), ROOT / "build/Release/tinta.exe")
