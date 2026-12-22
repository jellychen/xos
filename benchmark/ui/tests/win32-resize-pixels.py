"""Opt-in visible compositor check for the Windows stability fixture on an SDR desktop."""
import argparse
import ctypes as c
from ctypes import wintypes as w
from pathlib import Path
import subprocess
import time

user = c.WinDLL("user32", use_last_error=True)
user.SetProcessDpiAwarenessContext(c.c_void_p(-4))  # Physical pixels, per-monitor v2
user.WindowFromPoint.argtypes = [w.POINT]
user.WindowFromPoint.restype = w.HWND
user.SetWindowPos.argtypes = [w.HWND, w.HWND, c.c_int, c.c_int, c.c_int, c.c_int, w.UINT]
user.GetDC.restype = w.HDC
user.GetAncestor.restype = w.HWND
flush = c.windll.dwmapi.DwmFlush
gdi = c.WinDLL("gdi32", use_last_error=True)
gdi.CreateCompatibleDC.restype = w.HDC
gdi.CreateCompatibleBitmap.restype = w.HBITMAP
gdi.SelectObject.argtypes = [w.HDC, w.HGDIOBJ]
gdi.SelectObject.restype = w.HGDIOBJ
gdi.GetPixel.argtypes = [w.HDC, c.c_int, c.c_int]
gdi.GetPixel.restype = w.DWORD


def read_strip(origin, width, height, points):
    # One desktop transfer. Separate screen GetPixel calls can straddle multiple
    # compositor frames and miss a partially covered resize.
    screen = w.HDC(user.GetDC(None))
    memory = w.HDC(gdi.CreateCompatibleDC(screen))
    bitmap = w.HBITMAP(gdi.CreateCompatibleBitmap(screen, width, height))
    previous = None
    try:
        if not screen or not memory or not bitmap:
            raise c.WinError(c.get_last_error())
        previous = gdi.SelectObject(memory, bitmap)
        if not previous or not gdi.BitBlt(memory, 0, 0, width, height, screen,
                                         origin.x, origin.y, 0x00CC0020):  # SRCCOPY
            raise c.WinError(c.get_last_error())
        return [gdi.GetPixel(memory, x, y) for _, x, y, _ in points]
    finally:
        if previous:
            gdi.SelectObject(memory, previous)
        if bitmap:
            gdi.DeleteObject(bitmap)
        if memory:
            gdi.DeleteDC(memory)
        if screen:
            user.ReleaseDC(None, screen)


def find_window(process):
    found = []

    @c.WINFUNCTYPE(w.BOOL, w.HWND, w.LPARAM)
    def collect(hwnd, _):
        pid = w.DWORD()
        user.GetWindowThreadProcessId(w.HWND(hwnd), c.byref(pid))
        if pid.value == process.pid and user.IsWindowVisible(w.HWND(hwnd)):
            found.append(hwnd)
        return True

    for _ in range(100):
        user.EnumWindows(collect, 0)
        if found:
            return w.HWND(found[0])
        if process.poll() is not None:
            break
        time.sleep(.05)
    raise RuntimeError("No visible stability window")


def inspect_frame(hwnd, index):
    client = w.RECT()
    if not user.GetClientRect(hwnd, c.byref(client)):
        raise c.WinError(c.get_last_error())
    # The track at the physical right edge also detects an old width after shrinking.
    background, track = 0xFAF5F0, 0xF1EBE7  # COLORREF for #f0f5fa and #e7ebf1
    width, height = 180, client.bottom
    origin = w.POINT(client.right - width, 0)
    if client.right < width or height <= 100 or not user.ClientToScreen(hwnd, c.byref(origin)):
        raise RuntimeError("Invalid client rectangle for the resize probe")
    points = [("inner", 0, 100, background), ("bottom", 0, height - 1, background)]
    for y in (100, height // 2, height - 32):
        points.extend([("right", width - 34, y, background), ("track", width - 1, y, track)])
    for _, x, y, _ in points:
        point = w.POINT(origin.x + x, origin.y + y)
        if user.GetAncestor(w.HWND(user.WindowFromPoint(point)), 2) != hwnd.value:
            raise RuntimeError("Occluded or off-screen sample. Rerun on a clear desktop.")
    values = read_strip(origin, width, height, points)
    failures = 0
    for (area, x, y, expected), value in zip(points, values):
        if value != expected:
            failures += 1
            if failures == 1:
                print(f"Frame {index} at {area} ({x - width}, {y}) returned {value:#x}, "
                      f"strip {[hex(pixel) for pixel in values]}", flush=True)
    return failures, len(points)


def run(exe, mode, frames, scrolling):
    """Sample moving content and static content with no follow-up application frame."""
    command = [exe, "--native", mode, "--interactive"]
    if scrolling:
        command.append("--scroll")
    process = subprocess.Popen(command)
    hwnd = None
    failures = samples = 0
    try:
        hwnd = find_window(process)
        time.sleep(.4)
        rect = w.RECT()
        if not user.GetWindowRect(hwnd, c.byref(rect)):
            raise c.WinError(c.get_last_error())
        width, height = rect.right - rect.left, rect.bottom - rect.top
        # Temporarily keep only our own test window above other windows without activating it.
        if not user.SetWindowPos(hwnd, w.HWND(-1), 100, 100, width + 180, height + 180, 0x10):
            raise c.WinError(c.get_last_error())
        flush()
        flush()
        user.SendMessageW(hwnd, 0x231, 0, 0)  # WM_ENTERSIZEMOVE
        for i in range(frames):
            delta = abs(i % 40 - 20) * 9
            origin = 100 if i < frames // 2 else 280 - delta
            if not user.SetWindowPos(hwnd, 0, origin, origin, width + delta, height + delta, 0x14):
                raise c.WinError(c.get_last_error())
            if flush() != 0:
                raise RuntimeError("Desktop composition unavailable")
            failed, count = inspect_frame(hwnd, i)
            failures += failed
            samples += count
        user.SendMessageW(hwnd, 0x232, 0, 0)  # WM_EXITSIZEMOVE
        if not scrolling:
            # Inspect the display after the old swap chain has been detached.
            # No scroll animation should hide a missing or invalid final frame.
            time.sleep(.35)
            if flush() != 0:
                raise RuntimeError("Desktop composition unavailable")
            failed, count = inspect_frame(hwnd, "idle-after-resize")
            failures += failed
            samples += count
        # DWM animates the old screen rectangle after GetClientRect already reports
        # the new one. Isolate first-frame coverage on this test HWND only.
        for phase in ("settled", "first"):
            if phase == "first":
                disabled = w.BOOL(1)  # DWMWA_TRANSITIONS_FORCEDISABLED
                if c.windll.dwmapi.DwmSetWindowAttribute(hwnd, 3, c.byref(disabled), c.sizeof(disabled)) != 0:
                    raise RuntimeError("Could not disable transitions on the fixture window")
            # Repeat first-frame checks to catch timing-sensitive blank replacements.
            rounds = 1 if phase == "settled" else 8
            for step in range(rounds * 2):
                maximized = step % 2 == 0
                command = 3 if maximized else 9  # SW_MAXIMIZE, SW_RESTORE
                user.ShowWindow(hwnd, command)
                if phase == "settled":
                    time.sleep(.35)
                if flush() != 0 or bool(user.IsZoomed(hwnd)) != maximized:
                    raise RuntimeError("Maximize or restore did not complete")
                label = "maximize" if maximized else "restore"
                failed, count = inspect_frame(hwnd, f"{label}-{phase}-{step // 2 + 1}")
                failures += failed
                samples += count
        # Check both the warm and the reallocated presentation path. The first
        # composed frame must cover the client even with no animation to repair it.
        for delay in (0, 1.4):
            user.ShowWindow(hwnd, 6)  # SW_MINIMIZE
            if not user.IsIconic(hwnd):
                raise RuntimeError("Minimize did not complete")
            time.sleep(delay)
            user.ShowWindow(hwnd, 9)  # SW_RESTORE
            if flush() != 0 or user.IsIconic(hwnd):
                raise RuntimeError("Restore from minimize did not complete")
            failed, count = inspect_frame(hwnd, f"restore-after-{delay}s")
            failures += failed
            samples += count
    finally:
        if hwnd and process.poll() is None:
            user.PostMessageW(hwnd, 0x10, 0, 0)
        elif process.poll() is None:
            process.terminate()
        try:
            process.wait(timeout=5)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()
            raise
    scene = "scroll" if scrolling else "static"
    print(f"{mode} {scene}  {failures} mismatches in {samples} samples, exit {process.returncode}")
    return process.returncode == 0 and failures == 0


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--frames", type=int, default=180)
    args = parser.parse_args()
    if args.frames < 2:
        parser.error("At least two frames required")
    results = [run(args.executable.resolve(), mode, args.frames, scrolling)
               for mode in ("cpu", "gpu") for scrolling in (False, True)]
    raise SystemExit(0 if all(results) else 1)
