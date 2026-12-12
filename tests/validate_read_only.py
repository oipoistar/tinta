"""Check the real --read-only launch, with a second portable window open (#346).

Run from Windows after building Release. The test only sends messages to its
own windows, and refuses to start while another Tinta window is open.
"""
import ctypes as c
from ctypes import wintypes as w
from pathlib import Path
import shutil
import subprocess
import tempfile
import time
from contextlib import contextmanager

ROOT = Path(__file__).resolve().parents[1]
USER = c.WinDLL("user32", use_last_error=True)
USER.FindWindowW.argtypes = [w.LPCWSTR, w.LPCWSTR]
USER.FindWindowW.restype = w.HWND
USER.GetWindowThreadProcessId.argtypes = [w.HWND, c.POINTER(w.DWORD)]
USER.PostMessageW.argtypes = [w.HWND, w.UINT, w.WPARAM, w.LPARAM]
USER.GetWindowTextW.argtypes = [w.HWND, w.LPWSTR, c.c_int]
USER.IsWindowVisible.argtypes = [w.HWND]


def title(hwnd):
    text = c.create_unicode_buffer(512)
    USER.GetWindowTextW(hwnd, text, len(text))
    return text.value


def owned_window(kind, process):
    hwnd = USER.FindWindowW(kind, None)
    if hwnd and USER.IsWindowVisible(hwnd):
        owner = w.DWORD()
        USER.GetWindowThreadProcessId(hwnd, c.byref(owner))
        if owner.value == process.pid:
            return hwnd
    return None


def key(hwnd, vk):
    # WM_KEYDOWN and WM_KEYUP take the application message loop.
    for message, flags in [(0x100, 1), (0x101, 0xC0000001)]:
        if not USER.PostMessageW(hwnd, message, vk, flags):
            raise c.WinError(c.get_last_error())
    time.sleep(0.1)


@contextmanager
def launch(work, kind, mode, *args):
    directory = work / kind
    directory.mkdir()
    exe = directory / "tinta.exe"
    shutil.copyfile(ROOT / "build/Release/tinta.exe", exe)
    doc = directory / "read me.md"
    shutil.copyfile(ROOT / "tests/fixtures/reading-options.md", doc)
    settings = directory / "settings.ini"
    settings.write_text(
        "[Settings]\nhasAskedFileAssociation=1\ncheckUpdates=0\nopenInTabs=1\n"
        f"language=en\nopenMode={mode}\nescapeToExit=0\nstrictLineBreaks=0\n",
        encoding="ascii",
    )
    process = subprocess.Popen([str(exe), *args, doc.name], cwd=directory)
    try:
        until = time.monotonic() + 10
        while process.poll() is None and time.monotonic() < until:
            hwnd = owned_window(kind, process)
            if hwnd and doc.name in title(hwnd):
                yield process, hwnd, doc, settings
                return
            time.sleep(0.05)
        raise RuntimeError(f"No separate {kind} window opened for the test file")
    finally:
        if process.poll() is None:
            hwnd = owned_window(kind, process)
            if hwnd:
                USER.PostMessageW(hwnd, 0x10, 0, 0)  # WM_CLOSE
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.terminate()
                process.wait(timeout=5)


def verify(work):
    with launch(work, "Tinta", "reading") as (ordinary, first, _, _):
        assert "Read-only" not in title(first)
        with launch(work, "TintaReadOnly", "source", "--read-only", "--edit") as trial:
            reader, hwnd, doc, settings = trial
            assert "Read-only" in title(hwnd)
            for vk in [ord("E"), ord("X"), ord("F"), 27, 27]:
                key(hwnd, vk)
            assert reader.poll() is None, "Esc closed the read-only window"
            key(hwnd, ord("Q"))
            assert reader.wait(timeout=8) == 0
            assert doc.read_bytes() == (ROOT / "tests/fixtures/reading-options.md").read_bytes()
            saved = settings.read_text(encoding="utf-8-sig").splitlines()
            assert {"openMode=source", "strictLineBreaks=0", "escapeToExit=0"} <= set(saved)
        assert ordinary.poll() is None
        print("Read-only launch, keys, file bytes and opening preference passed.")


if __name__ == "__main__":
    if any(USER.FindWindowW(kind, None) for kind in ("Tinta", "TintaReadOnly")):
        raise SystemExit("Close Tinta before running this check.")
    with tempfile.TemporaryDirectory(dir=ROOT / "build") as folder:
        verify(Path(folder))
