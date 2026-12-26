"""Exercise Windows market UI using an isolated validation host and signed local mirror.

python tests/market_flow.py build-market [--legacy-host build-sync/zbox-host-validation.exe --legacy-full dist/zbox-1.1.2-full.nupkg]
python tests/market_flow.py build-market --home-only
python tests/market_flow.py build-market --import-only
"""
import argparse
import ctypes as C
from ctypes import wintypes as W
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import time
import zipfile
from contextlib import contextmanager

u = C.windll.user32
u.SetThreadDpiAwarenessContext(C.c_void_p(-4))
u.SendMessageW.argtypes = [W.HWND, W.UINT, W.WPARAM, W.LPARAM]
u.SendMessageW.restype = W.LPARAM
u.PostMessageW.argtypes = [W.HWND, W.UINT, W.WPARAM, W.LPARAM]
send = u.SendMessageW
post = u.PostMessageW


def windows(parent=None, pid=None, visible=True):
    handles = []

    @C.WINFUNCTYPE(W.BOOL, W.HWND, W.LPARAM)
    def collect(h, _):
        owner = W.DWORD()
        u.GetWindowThreadProcessId(h, C.byref(owner))
        if (not pid or owner.value == pid) and (not visible or u.IsWindowVisible(h)):
            handles.append(h)
        return True
    if parent:
        u.EnumChildWindows(parent, collect, 0)
    else:
        u.EnumWindows(collect, 0)
    return handles


def cls(h):
    name = C.create_unicode_buffer(128)
    u.GetClassNameW(h, name, len(name))
    return name.value


def title(h):
    value = C.create_unicode_buffer(256)
    send(h, 13, len(value), C.addressof(value))
    return value.value


def bounds(h, client=False):
    r = W.RECT()
    (u.GetClientRect if client else u.GetWindowRect)(h, C.byref(r))
    return (r.left, r.top, r.right, r.bottom)


def wait(condition, timeout=12):
    start = time.perf_counter()
    while time.perf_counter() - start < timeout:
        result = condition()
        if result:
            return result
        time.sleep(.05)
    raise TimeoutError(f"Timed out at line {condition.__code__.co_firstlineno}")


def read(file):
    return json.loads(file.read_text(encoding="utf-8-sig"))


def record(root, app):
    try:
        return read(root / "plugins" / app / "record.json")
    except (FileNotFoundError, PermissionError, json.JSONDecodeError):
        return {}


def installed(root):
    return {f.parent.name: r["version"] for f in (root / "plugins").glob("*/record.json")
            if (r := record(root, f.parent.name)).get("installed")}


def button(h, number):
    return next((c for c in windows(h) if u.GetDlgCtrlID(c) == number and u.IsWindowEnabled(c)), None)


def click(c, standard=False):
    _, _, w, h = bounds(c, True)
    assert w > 0 and h > 0 and u.IsWindowEnabled(c)
    if standard:
        # Captured pointer moves can cancel a synthetic click between two
        # separate messages. Let the button dispatch both events together.
        send(c, 0xF5, 0, 0)  # BM_CLICK
        return
    pt = w // 2 | ((h // 2) << 16)
    send(c, 513, 1, pt)
    send(c, 514, 0, pt)


def press(h, number):
    c = wait(lambda: button(h, number))
    # Home cards use their own pointer and drag handling.
    card = 10 <= number <= 28 or 700 <= number < 800
    click(c, standard=cls(c) == "Button" and not card)
    time.sleep(.09)


def pointer_idle():
    # Avoid starting a captured drag during a physical mouse move.
    # Never reposition the user's cursor.
    start, end = W.POINT(), W.POINT()
    if not u.GetCursorPos(C.byref(start)):
        return False
    time.sleep(.1)
    return u.GetCursorPos(C.byref(end)) and (start.x, start.y) == (end.x, end.y)


def drag_message(source, message, x, y):
    # The captured button itself moves during the preview.
    left, top, _, _ = bounds(source)
    send(source, message, int(message != 514), ((x-left) & 65535) | (((y-top) & 65535) << 16))


def query(h, text, enter=False):
    edit = wait(lambda: next((x for x in windows(h) if cls(x).lower() == "edit"), None))
    buf = C.create_unicode_buffer(text)
    send(edit, 12, 0, C.addressof(buf))
    if enter:
        send(edit, 256, 13, 0)
    time.sleep(.35)


def snapshot(h, file):
    """Capture only the test window. Pillow is optional, not needed for assertions."""
    try:
        from PIL import ImageGrab
    except ImportError:
        return
    ImageGrab.grab(window=h).save(file)


@contextmanager
def host(exe, local, mirror=None, legacy=False):
    local.mkdir(exist_ok=True, parents=True)
    assert exe.name.lower() == "zbox-host-validation.exe"
    args = [str(exe), "--preview", "1", "--validation-local", str(local)]
    if mirror:
        args += ["--validation-market", str(mirror)]
    start = time.perf_counter()
    proc = subprocess.Popen(args, cwd=exe.parent, env={**os.environ, "TMP":str(local.parent), "TEMP":str(local.parent)})

    def top():
        if proc.poll() is not None:
            raise RuntimeError(f"Validation host exited {proc.returncode}")
        return next((w for w in windows(pid=proc.pid) if cls(w).startswith("ZboxHostValidation")
                     or cls(w) == "zBox.RecoveryReminder"), None)
    try:
        h = wait(top)
        if legacy and cls(h) == "zBox.RecoveryReminder":
            post(h, 273, 1, 0)
            wait(lambda: not u.IsWindow(h))
            h = wait(top)
        assert cls(h).startswith("ZboxHostValidation"), cls(h)
        wait(lambda: u.IsWindowEnabled(h) and (button(h, 200) or button(h, 30500)), 35)
        print("Host ready ms", round(1000*(time.perf_counter()-start)), "dpi", u.GetDpiForWindow(h),
              "client", bounds(h, True), "pid", proc.pid, flush=True)
        time.sleep(.45)
        yield h, proc
        post(h, 273, 299, 0)
        assert proc.wait(15) == 0
    except Exception:
        for w in windows(pid=proc.pid):
            print("Window", cls(w), [(u.GetDlgCtrlID(x), cls(x)) for x in windows(w)][:55])
        raise
    finally:
        if proc.poll() is None:
            proc.terminate()
            proc.wait(8)


def prepare_legacy(args, folder):
    # The validation launcher isolates profile and startup actions. Every package
    # comes from the previous shipped Full archive, including rebuilt native apps.
    archive, launcher = args.legacy_full.resolve(), args.legacy_host.resolve()
    checksums = (archive.parent / "SHA256SUMS.txt").read_text(encoding="utf-8-sig")
    digest = hashlib.sha256(archive.read_bytes()).hexdigest()
    assert any(row.split() == [digest, archive.name] for row in checksums.splitlines())
    old = folder / "legacy"
    (old / "Bundled").mkdir(parents=True)
    shutil.copy2(launcher, old / launcher.name)
    with zipfile.ZipFile(archive) as data:
        for path in data.namelist():
            if not path.startswith("lib/app/"):
                continue
            relative = path[len("lib/app/"):]
            if (relative.startswith(("Bundled/", "generated/")) or relative in
                    {"zbox-web-container.exe", "velopack_libc.dll"}) and not path.endswith("/"):
                target = (old / relative).resolve()
                assert target.is_relative_to(old)
                target.parent.mkdir(exist_ok=True, parents=True)
                target.write_bytes(data.read(path))
    legacy_ids = set(ids) - {"official.computer-info"}
    assert {path.stem for path in (old / "Bundled").glob("*.zhplugin")} == legacy_ids
    local = folder / "upgrade" / "Local"
    root = local / "zBox"
    with host(old / launcher.name, local, legacy=True) as (h, _):
        assert set(installed(root)) == legacy_ids
        # Save a custom order via the old drag gesture.
        wait(pointer_idle)
        src, dst = button(h, 11), button(h, 10)
        assert src and dst
        a, b, _, _ = bounds(src)
        x, y, right, bottom = bounds(dst)
        x, y = (x+right)//2, (y+bottom)//2
        drag_message(src, 513, a+20, b+20)
        drag_message(src, 512, x, y)
        drag_message(src, 514, x, y)
        saved = read(root / "preferences.json")
        assert saved["order"] and saved["order"].index("official.pin") < saved["order"].index("official.screenshot"), saved["order"]
        print("Old order", saved["order"], flush=True)
        post(h, 273, 310, 0)
        wait(lambda: record(root, "official.screenshot").get("enabled") is False)
        wait(lambda: button(h, 200))
    sample = root / "business" / "official.json" / "sentinel.txt"
    sample.parent.mkdir(exist_ok=True, parents=True)
    sample.write_text("Keep this data", encoding="utf-8")
    print("Legacy source:", digest, "installed:", len(installed(root)), flush=True)
    return local


def arguments():
    parser = argparse.ArgumentParser()
    parser.add_argument("build", type=Path)
    parser.add_argument("--legacy-host", type=Path)
    parser.add_argument("--legacy-full", type=Path)
    parser.add_argument("--check-import", action="store_true", help="exercise the Windows file picker")
    subset = parser.add_mutually_exclusive_group()
    subset.add_argument("--home-only", action="store_true", help="only exercise the seven-card Home grid")
    subset.add_argument("--import-only", action="store_true", help="only exercise local imports, permissions and recovery")
    return parser.parse_args()


def uninstall(h, proc, app, confirm):
    post(h, 273, 30100+ids.index(app), 0)
    dialog = wait(lambda: next((w for w in windows(pid=proc.pid) if cls(w) == "zBox.RecoveryReminder"), None))
    snapshot(dialog, folder / "confirm.png")
    if confirm:
        post(dialog, 273, 1, 0)
    else:
        post(dialog, 256, 27, 0)
    wait(lambda: not u.IsWindow(dialog))
    wait(lambda: button(h, 200))


def fresh():
    local = folder / "fresh" / "Local"
    mirror = folder / "mirror"
    shutil.copytree(build / "Market", mirror)
    root = local / "zBox"
    app = "official.json"
    n = ids.index(app)
    with host(exe, local, mirror) as (h, _):
        assert not installed(root)
        snapshot(h, folder / "welcome.png")
        press(h, 30502)
        assert not button(h, 30501)
        press(h, 30503)
        press(h, 30600)
        snapshot(h, folder / "all.png")
        press(h, 30603)
        press(h, 30600)
        press(h, 30500)
        assert not installed(root)
        wait(lambda: button(h, 30509))
        snapshot(h, folder / "empty.png")
    with host(exe, local, mirror) as (h, proc):
        assert not button(h, 30500) and not installed(root)
        query(h, "json")
        snapshot(h, folder / "search.png")
        press(h, 1000+n)
        time.sleep(.55)
        snapshot(h, folder / "details.png")
        press(h, 30000+n)
        wait(lambda: record(root, app).get("enabled"))
        wait(lambda: button(h, 200))
        assert list(installed(root)) == [app]
        press(h, 204)
        wait(lambda: button(h, 13))
        query(h, "")
        press(h, 201)
        snapshot(h, folder / "discover.png")
        press(h, 262)
        snapshot(h, folder / "developers.png")
        press(h, 202)
        snapshot(h, folder / "mine.png")
        press(h, 30200+n)
        wait(lambda: record(root, app).get("enabled") is False)
        wait(lambda: button(h, 200))
        press(h, 30612)
        assert button(h, 30200+n)
        press(h, 30200+n)
        wait(lambda: record(root, app).get("enabled"))
        wait(lambda: button(h, 200))
        press(h, 30610)
        press(h, 30300+n)
        snapshot(h, folder / "settings.png")
        press(h, 204)
        press(h, 206)
        snapshot(h, folder / "stats.png")
        press(h, 208)
        snapshot(h, folder / "general.png")
        press(h, 202)
        sentinel = root / "business" / app / "sentinel.txt"
        sentinel.parent.mkdir(exist_ok=True, parents=True)
        sentinel.write_text("kept", encoding="utf-8")
        uninstall(h, proc, app, False)
        assert installed(root) == {app:versions[app]}
        uninstall(h, proc, app, True)
        wait(lambda: record(root, app).get("installed") is False)
        assert sentinel.read_text(encoding="utf-8") == "kept"
    with host(exe, local, mirror) as (h, _):
        assert not installed(root) and not button(h, 30500)
        query(h, "json")
        press(h, 30000+n)
        wait(lambda: record(root, app).get("installed"))
        wait(lambda: button(h, 13))
        assert sentinel.read_text(encoding="utf-8") == "kept"
    local = folder / "batch" / "Local"
    root = local / "zBox"
    package = mirror / "packages" / "official.recording" / (versions["official.recording"] + ".zbox")
    original = package.read_bytes()
    package.write_bytes(original[:20]+bytes([original[20]^1])+original[21:])
    with host(exe, local, mirror) as (h, proc):
        click(button(h, 30501))
        press(h, 30504)
        wait(lambda: button(h, 30501))
        assert len(installed(root)) < 3
        press(h, 30501)
        wait(lambda: button(h, 30505), 30)
        snapshot(h, folder / "retry.png")
        assert set(installed(root)) == {"official.screenshot", "official.clipboard"}
        untouched = record(root, "official.screenshot")
        press(h, 30505)
        wait(lambda: button(h, 30505), 25)
        assert record(root, "official.screenshot") == untouched
        package.write_bytes(original)
        # Changing the selection after a failed batch must include the new item.
        press(h, 30400+ids.index("official.json"))
        press(h, 30501)
        wait(lambda: button(h, 200), 25)
        assert set(installed(root)) == {"official.screenshot", "official.clipboard", "official.recording", "official.json"}
        assert record(root, "official.screenshot") == untouched
        # Installation or re-enabling alone must never start history collection.
        clip = "official.clipboard"
        config = root / "business" / clip / "settings.json"
        wait(lambda: button(h, 17))
        press(h, 17)
        for enabled in [False, True]:
            press(h, 350)
            wait(lambda: record(root, clip).get("enabled") is enabled)
            wait(lambda: button(h, 350))
        assert not config.exists() or read(config).get("collectionEnabled") != "true"
        post(h, 273, 351, 0)
        confirm = wait(lambda: next((w for w in windows(pid=proc.pid) if cls(w) == "zBox.RecoveryReminder"), None))
        snapshot(confirm, folder / "clipboard-approval.png")
        post(confirm, 256, 27, 0)
        wait(lambda: not u.IsWindow(confirm))
        assert not config.exists() or read(config).get("collectionEnabled") != "true"
        print("PASS clipboard privacy after installation, re-enable and cancel", flush=True)
    print("PASS Welcome, skip, category, search, details, install, manage, disable, enable, uninstall cancel/confirm, data retention, batch cancel, tamper and retry", flush=True)


def home_cards(h):
    # HWND creation order changes as the viewport scrolls and results are filtered.
    return sorted((c for c in windows(h) if cls(c) == "Button" and
                   (10 <= u.GetDlgCtrlID(c) <= 28 or 700 <= u.GetDlgCtrlID(c) < 800)),
                  key=lambda c: bounds(c)[1::-1])


def grid_size(h, cards):
    assert len(cards) > 4 and not title(next(c for c in windows(h) if cls(c).lower() == "edit"))
    dpi = u.GetDpiForWindow(h)
    origin = W.POINT()
    u.ClientToScreen(h, C.byref(origin))
    _, _, width, height = bounds(h, True)
    frames = [bounds(c) for c in cards]
    first, top, right, bottom = frames[0]
    pitch = frames[4][1]-top
    assert abs(first-origin.x-32*dpi/96) <= 1, (origin.x, dpi, frames)
    assert abs(origin.x+width-frames[3][2]-32*dpi/96) <= 2
    assert abs(top-origin.y-150*dpi/96) <= 1
    assert abs(bottom-top-68*dpi/96) <= 1 and abs(pitch-78*dpi/96) <= 1
    for i, (x, y, r, b) in enumerate(frames):
        row, col = divmod(i, 4)
        assert x == frames[col][0] and r == frames[col][2], frames
        assert abs((r-x)-(right-first)) <= 2 and b-y == bottom-top, frames
        assert abs(y-top-row*78*dpi/96) <= 1 and b <= origin.y+height-59*dpi/96+1, frames
        if col:
            assert abs(x-frames[i-1][2]-8*dpi/96) <= 2, frames
    return bottom-top, pitch


def drag_across_rows(h, preferences):
    cards = home_cards(h)
    assert len(cards) == 7
    frames = [bounds(c) for c in cards]
    source = cards[0]
    saved = read(preferences)["order"]

    def center(i):
        left, top, right, bottom = frames[i]
        return (left+right)//2, (top+bottom)//2

    def preview(x, y):
        # Capture also delivers real pointer moves between synthetic messages.
        # Only sample the layout while the dragged card is at the requested point.
        for _ in range(5):
            drag_message(source, 512, x, y)
            peers = [bounds(c) for c in cards[1:]]
            left, top, right, bottom = bounds(source)
            if ((left+right)//2, (top+bottom)//2) == (x, y):
                return peers
        raise AssertionError(("Drag missed target", (x, y), bounds(source)))

    for release in ["empty", "escape", "commit"]:
        wait(pointer_idle)
        drag_message(source, 513, *center(0))
        peers = preview(*center(6))
        assert [f[:2] for f in peers] == [f[:2] for f in frames[:-1]], (release, peers, frames)
        assert read(preferences)["order"] == saved
        if release == "empty":
            empty = center(3)[0], center(6)[1]
            assert preview(*empty) == frames[1:]
            drag_message(source, 514, *empty)
        elif release == "escape":
            send(source, 256, 27, 0)
        else:
            drag_message(source, 514, *center(6))
            break
        assert [bounds(c) for c in cards] == frames and read(preferences)["order"] == saved


def check_mixed_results(h, installed_ids):
    # Force a short work area. With two grid rows, the first page holds fewer
    # results than a page containing only the shorter market suggestions.
    a, b, r, bottom = bounds(h)
    dpi = u.GetDpiForWindow(h)
    client = bounds(h, True)
    flags = 0x400 | 0x10 | 0x04 | 0x02  # NOSENDCHANGING, NOACTIVATE, NOZORDER, NOMOVE
    assert u.SetWindowPos(h, 0, 0, 0, r-a, bottom-b-client[3]+round(480*dpi/96), flags)
    query(h, "official.")
    bar = next(c for c in windows(h) if cls(c).lower() == "scrollbar")
    assert len(home_cards(h)) == len(installed_ids)
    expected = {i for i, app in enumerate(ids) if app not in installed_ids}
    seen = set()
    for _ in range(len(ids)):
        visible = {u.GetDlgCtrlID(c)-1000: c for c in windows(h) if 1000 <= u.GetDlgCtrlID(c) < 1000+len(ids)}
        for index, tile in visible.items():
            action = button(h, 30000+index)
            assert action and bounds(tile)[2] < bounds(action)[0]
            assert bounds(tile)[1] <= bounds(action)[1] < bounds(action)[3] <= bounds(tile)[3]
            for control in (tile, action):
                x, y, right, edge = bounds(control)
                point = W.POINT((x+right)//2, (y+edge)//2)
                u.ScreenToClient(h, C.byref(point))
                assert u.ChildWindowFromPointEx(h, point, 3) == control
        seen.update(visible)
        pos = u.GetScrollPos(bar, 2)
        send(h, 277, 3, bar)  # SB_PAGEDOWN
        if u.GetScrollPos(bar, 2) == pos:
            break
    assert seen == expected, (seen, expected)
    send(h, 277, 6, bar)
    assert u.SetWindowPos(h, 0, 0, 0, r-a, bottom-b, flags)
    wait(lambda: bounds(h, True) == client and any(button(h, 1000+i) for i in expected))
    time.sleep(.2)  # Allow the composited frame to present at the restored window size.
    snapshot(h, folder / "grid-mixed-results.png")
    query(h, "")


def check_home_grid():
    local = folder / "grid" / "Local"
    root = local / "zBox"
    preferences = root / "preferences.json"
    apps = {23: "official.calendar", 18: "official.daily-reminder", 19: "official.input-source",
            22: "official.wechat-editor", 24: "official.image-workbench", 25: "official.translator",
            13: "official.json"}

    def order():
        return [apps[u.GetDlgCtrlID(c)] for c in home_cards(h)]

    # Finishing the welcome batch navigates home, then refreshes the market
    # layout. The first set of visible card windows can be destroyed mid-read.
    previous = None

    def settled_cards():
        nonlocal previous
        cards = home_cards(h)
        current = [(c, bounds(c)) for c in cards]
        stable = current == previous and len(cards) == len(apps) and all(u.IsWindowVisible(c) for c in cards)
        previous = current
        return cards if stable else None

    with host(exe, local, build / "Market") as (h, _):
        press(h, 30502)
        press(h, 30600)
        for app in apps.values():
            send(h, 273, 30400+ids.index(app), 0)
        press(h, 30501)
        wait(lambda: button(h, 200), 35)
        assert set(installed(root)) == set(apps.values())
        cards = wait(settled_cards)
        original = [apps[u.GetDlgCtrlID(c)] for c in cards]
        assert len(original) == 7 and set(original) == set(apps.values())
        measured = grid_size(h, cards)
        snapshot(h, folder / "grid.png")
        drag_across_rows(h, preferences)
        moved = original[1:] + original[:1]
        assert order() == moved
        assert [app for app in read(preferences)["order"] if app in apps.values()] == moved
        query(h, "official.json")
        assert order() == ["official.json"]
        press(h, 240)
        assert order() == moved
        check_mixed_results(h, set(apps.values()))
        assert order() == moved
        query(h, "official.input-source")
        edit = next(c for c in windows(h) if cls(c).lower() == "edit")
        send(edit, 269, 0, 0)  # WM_IME_STARTCOMPOSITION
        send(edit, 256, 13, 0)
        assert order() == ["official.input-source"], "IME confirmation must not launch the card"
        send(edit, 270, 0, 0)  # WM_IME_ENDCOMPOSITION
        send(edit, 256, 13, 0)
        wait(lambda: button(h, 590))
        press(h, 200)
        assert order() == moved
        press(h, 208)
        press(h, 253)
        press(h, 343)
        assert read(preferences)["showHomeShortcuts"] is False
        press(h, 200)
        assert order() == moved and grid_size(h, home_cards(h)) == measured
        snapshot(h, folder / "grid-hidden-keys.png")
    with host(exe, local, build / "Market") as (h, _):
        assert order() == moved and grid_size(h, home_cards(h)) == measured
        assert read(preferences)["showHomeShortcuts"] is False
    print("PASS four columns, left-aligned last row, drag preview, empty cell and Esc cancel, "
          "cross-row drop, mixed results paging, IME and Enter, shortcut visibility and restart", moved, flush=True)


def geometry(h, count, open_last=False):
    bar = next((x for x in windows(h) if cls(x).lower() == "scrollbar"), None)
    if bar:
        send(h, 277, 6, bar)
    cards = home_cards(h)
    height, pitch = grid_size(h, cards)
    first_ids = [u.GetDlgCtrlID(c) for c in cards]
    if bar:
        assert len(cards) < count and len(cards) % 4 == 0
        send(h, 522, (-120 & 65535) << 16, 0)
        assert u.GetDlgCtrlID(home_cards(h)[0]) != first_ids[0]
        send(h, 277, 7, bar)
        cards = home_cards(h)
        assert grid_size(h, cards) == (height, pitch)
    else:
        assert len(cards) == count
    assert len(cards) % 4 == count % 4
    last = cards[-1]
    x, y, right, bottom = bounds(last)
    a, b, end, edge = bounds(h)
    assert a <= x < right <= end and b <= y < bottom <= edge
    point = W.POINT((x+right)//2, (y+bottom)//2)
    u.ScreenToClient(h, C.byref(point))
    assert u.ChildWindowFromPointEx(h, point, 3) == last
    name = title(last)
    print("Home client", bounds(h, True), "height", height, "pitch", pitch, "scrolled", bool(bar), "last", name,
          "bounds", (x-a, y-b, right-a, bottom-b), "center hit OK", flush=True)
    assert name in {"电脑信息", "Computer Info"}
    if open_last:
        assert bar, "Expected the shorter window to require scrolling"
        snapshot(h, folder / "home-last-row.png")
        before = set(windows())
        start = time.perf_counter()
        click(last)
        # Other web app tests can create windows of the same class concurrently.
        w = wait(lambda: next((q for q in windows() if q not in before and
                               cls(q) == "zBoxWebContainer" and title(q) == name), None), 20)
        print("Last row launched", title(w), "ms", round(1000*(time.perf_counter()-start)), flush=True)
        # PrintWindow cannot reliably capture accelerated WebView2 content.
        # Verify the app's own open count and visible time after the host exits.
        time.sleep(.5)
        post(w, 16, 0, 0)
        wait(lambda: not u.IsWindowVisible(w))
    if bar:
        send(h, 277, 6, bar)
    assert [u.GetDlgCtrlID(c) for c in home_cards(h)] == first_ids
    return height, pitch


def upgrade(local):
    root = local / "zBox"
    previous = installed(root)
    settings = read(root / "preferences.json")
    computer = "official.computer-info"
    updated = {app: version for app, version in versions.items() if app != computer}
    assert set(previous) == set(updated) and previous != updated
    offline = folder / "offline"
    offline.mkdir()
    with host(exe, local, offline) as (h, _):
        wait(lambda: button(h, 200))
        assert not button(h, 30500) and installed(root) == previous
        snapshot(h, folder / "upgrade.png")
        assert not record(root, "official.screenshot")["enabled"]
    with host(exe, local, build / "Market") as (h, _):
        wait(lambda: button(h, 200))
        assert installed(root) == previous
        press(h, 202)
        press(h, 30611)
        snapshot(h, folder / "updates.png")
        press(h, 30506)
        wait(lambda: installed(root) == updated, 110)
        wait(lambda: button(h, 200) and not button(h, 30506))
        assert not record(root, "official.screenshot")["enabled"]
        print("PASS update all, disabled state retained", flush=True)
        press(h, 200)
        wait(lambda: home_cards(h))
        previous_order = [title(c) for c in home_cards(h)]
        press(h, 201)
        press(h, 262)
        press(h, 30000+ids.index(computer))
        wait(lambda: installed(root) == versions and button(h, 200))
        press(h, 200)
        wait(lambda: home_cards(h))
        assert [title(c) for c in home_cards(h)][:len(previous_order)] == previous_order
        # The disabled direct-action screenshot tool is absent from Home.
        count = len(versions)-1
        a = geometry(h, count)
        first_page = [title(c) for c in home_cards(h)]
        x, y, r, b = bounds(h)
        u.SetWindowPos(h, 0, x, y, r-x-80, b-y-155, 4)
        time.sleep(.3)
        assert geometry(h, count, True) == a
        u.SetWindowPos(h, 0, x, y, r-x, b-y, 4)
        query(h, "Computer Info")
        assert len(home_cards(h)) == 1 and title(home_cards(h)[0]) in {"电脑信息", "Computer Info"}
        query(h, "")
        assert [title(c) for c in home_cards(h)] == first_page
        snapshot(h, folder / "home.png")
    usage = read(root / "business" / computer / "preferences.json")
    assert usage["opens"] == 1 and usage["visibleMilliseconds"] > 0, usage
    print("PASS Computer Info opened once, visible ms", usage["visibleMilliseconds"], flush=True)
    with host(exe, local, offline) as (h, _):
        wait(lambda: button(h, 200))
        assert installed(root) == versions
        assert [title(c) for c in home_cards(h)] == first_page
        press(h, 202)
        assert not button(h, 30506)
    after = read(root / "preferences.json")
    for key in ["order", "windowsShortcuts", "theme", "language"]:
        assert settings[key] == after[key], key
    assert (root/"business"/"official.json"/"sentinel.txt").read_text(encoding="utf-8") == "Keep this data"
    print("PASS offline upgrade, order, shortcuts, data, high-DPI sizing, last row and repeat restart", flush=True)


def check_import():
    base = folder / "local-import"
    base.mkdir()
    local = base / "Local"
    root = local / "zBox"
    packages = build / "Market" / "packages"
    source = next((packages / "official.json").glob("*.zbox"))
    native = next((packages / "official.pin").glob("*.zbox"))
    for file, app, archive in [("a.zbox", "sample.pin", native), ("b.zbox", "sample.json", source)]:
        with zipfile.ZipFile(archive) as data, zipfile.ZipFile(base / file, "w", compression=zipfile.ZIP_DEFLATED) as writer:
            for entry in data.namelist():
                item = data.read(entry)
                if entry == "manifest.json":
                    meta = json.loads(item)
                    meta.update(id=app, name=app)
                    item = json.dumps(meta).encode()
                writer.writestr(entry, item)
    shutil.copy2(source, base / "reserved.zbox")
    shutil.copy2(base / "b.zbox", base / "renamed.zhplugin")
    with host(exe, local, build / "Market") as (h, proc):
        press(h, 30500)
        press(h, 202)

        def choose(name, command=30508):
            wait(lambda: button(h, command))
            post(h, 273, command, 0)
            dialog = wait(lambda: next((w for w in windows(pid=proc.pid) if cls(w) == "#32770"), None))
            edit = wait(lambda: next((w for w in windows(dialog) if cls(w) == "Edit" and u.GetDlgCtrlID(w) == 1148), None))
            types = wait(lambda: button(dialog, 1136))  # cmb1, file type selector
            assert send(types, 0x146, 0, 0) == 1 and title(types) == "ZBox (*.zbox)", title(types)
            buf = C.create_unicode_buffer(name)
            send(edit, 12, 0, C.addressof(buf))
            post(dialog, 273, 1, 0)
            wait(lambda: not u.IsWindow(dialog))

        def reminder():
            return wait(lambda: next((w for w in windows(pid=proc.pid) if cls(w) == "zBox.RecoveryReminder"), None))

        def confirm_action(approve, cancel_key=27):
            confirm = reminder()
            assert button(confirm, 1), "expected a confirmation with an explicit action"
            if approve:
                post(confirm, 273, 1, 0)
            else:
                post(confirm, 256, cancel_key, 0)
            wait(lambda: not u.IsWindow(confirm))
            wait(lambda: button(h, 200))

        # Windows lets users type filenames that bypass the selected filter.
        # A single invalid suffix rejects the entire batch before confirmation.
        invalid = base / "renamed.zhplugin"
        for selection in [str(invalid), f'"{base / "a.zbox"}" "{invalid}"']:
            choose(selection)
            notice = reminder()
            assert not button(notice, 1) and ".zbox" in title(button(notice, 102))
            post(notice, 256, 27, 0)
            wait(lambda: not u.IsWindow(notice) and button(h, 30508))
            assert not installed(root)

        choose(str(base / "a.zbox"))
        warning = title(button(reminder(), 103))
        assert "可信" in warning or "trusted" in warning, warning
        confirm_action(False)
        assert not installed(root)
        choose(str(base / "reserved.zbox"))
        press(h, 35003)  # Reserved IDs fail before the confirmation dialog.
        assert not installed(root)
        choose(f'"{base / "a.zbox"}" "{base / "b.zbox"}"')
        confirm_action(True)
        wait(lambda: set(installed(root)) == {"sample.pin", "sample.json"})
        wait(lambda: button(h, 30508))
        print("PASS .zbox-only filter, renamed and mixed-file rejection, native trust, cancel, reserved ID and two .zbox imports", flush=True)

        fixture = Path(__file__).parent / "fixtures" / "manifest" / "offline.json"
        meta = read(fixture)
        meta["summary"] = "独立草稿编辑器"
        meta["integration"]["locales"]["en"]["summary"] = "Continue writing offline"
        meta["integration"]["locales"]["zh-CN"] = {"name": "离线编辑器"}
        app = meta["id"]
        business = root / "business" / app
        icon = Path(__file__).parents[1] / "resources" / "brand.png"

        def package(name, manifest):
            target = base / name
            with zipfile.ZipFile(target, "w", compression=zipfile.ZIP_DEFLATED) as archive:
                archive.writestr("manifest.json", json.dumps(manifest).encode())
                archive.writestr("index.html", '<!doctype html><title>Offline</title><p>Local</p>')
                archive.write(icon, "icon.png")
            return str(target)

        def reject(file):
            choose(file)
            wait(lambda: button(h, 35003))
            assert not button(h, 35002), "invalid packages must not offer Continue"
            press(h, 35003)

        def consent(approve, cancel_key=27):
            wait(lambda: button(h, 35002))
            post(h, 273, 35002, 0)
            confirm_action(approve, cancel_key)

        def local_state():
            return record(root, app).get("offline", {})

        mac_only = {**meta, "platforms": ["macos"], "platformVersions": {}}
        reject(package("mac-only.zbox", mac_only))
        current = package("shared.zbox", meta)
        choose(current)
        wait(lambda: button(h, 35002))
        snapshot(h, folder / "offline-review.png")
        consent(False, 13)  # Return, like Escape, must choose the safe action.
        assert app not in installed(root)
        consent(True)
        wait(lambda: button(h, 35004))
        assert record(root, app)["enabled"] and not (root / "plugins" / app / "opened").exists()
        assert set(local_state()["grants"]) == set(meta["capabilities"])
        snapshot(h, folder / "offline-detail.png")
        press(h, 35000)
        reject(current)
        reject(package("collision.zbox", {**meta, "name": "Changed"}))
        reject(package("changed-data.zbox", {**meta, "version": "1.1.0", "dataVersion": 2}))
        assert installed(root)[app] == meta["version"]

        # Metadata search spans both languages. Permission purposes are only indexed in My.
        query(h, "storage.writeText")
        assert button(h, 34000) and not button(h, 34001)
        query(h, "Save drafts")
        assert button(h, 34000) and not button(h, 34001)
        query(h, "Local import")
        assert button(h, 34000) and button(h, 34001)
        query(h, "离线编辑器")
        assert button(h, 34000) and not button(h, 34001)
        press(h, 34000)
        press(h, 35000)
        assert button(h, 34000) and not button(h, 34001)
        press(h, 201)
        query(h, "Continue writing", enter=True)
        press(h, 35005)
        press(h, 204)
        press(h, 35000)
        assert button(h, 800) and not button(h, 801)
        press(h, 200)
        query(h, "独立草稿编辑器")
        assert button(h, 700) and not button(h, 701)
        snapshot(h, folder / "offline-home.png")
        press(h, 202)
        press(h, 34000)  # example.offline sorts before both sample.* apps.
        press(h, 35008)
        snapshot(h, folder / "offline-rights.png")
        press(h, 35100)
        wait(lambda: local_state().get("grants") == ["storage.writeText"])
        press(h, 35200)
        settings = business / "settings.json"
        wait(lambda: settings.is_file() and read(settings).get("web.count") == "false")
        for index, value in ((1, "Draft title"), (2, "24")):
            edit = wait(lambda: button(h, 35200 + index))
            buf = C.create_unicode_buffer(value)
            send(edit, 12, 0, C.addressof(buf))
            press(h, 35300 + index)
        combo = wait(lambda: button(h, 35203))
        assert send(combo, 0x14E, 1, 0) == 1  # CB_SETCURSEL
        send(h, 273, 35203 | (1 << 16), combo)  # CBN_SELCHANGE
        expected = {"web.count": "false", "web.title": "Draft title", "web.size": "24", "web.font": "Mono"}
        assert expected.items() <= read(settings).items()
        press(h, 204)
        press(h, 35004)
        opened = root / "plugins" / app / "opened"
        wait(opened.exists, 25)
        press(h, 35006)
        wait(lambda: record(root, app).get("enabled") is False)
        assert not button(h, 35004)
        later = {**meta, "version": "1.1.0", "capabilities": [*meta["capabilities"], "clipboard.writeText"],
                 "purposes": {**meta["purposes"], "clipboard.writeText": "Copy results"}}
        update = package("update.zbox", later)
        choose(update, 35009)
        wait(lambda: button(h, 35002))
        snapshot(h, folder / "offline-update.png")
        consent(True)
        wait(lambda: button(h, 35010))
        assert local_state()["previousVersion"] == meta["version"]
        assert local_state()["grants"] == ["storage.writeText"]
        assert not record(root, app)["enabled"]
        press(h, 35010)
        consent(True)
        wait(lambda: button(h, 35006))
        assert installed(root)[app] == meta["version"] and not record(root, app)["enabled"]
        assert expected.items() <= read(settings).items()
        press(h, 35000)
        reject(package("changed-update.zbox", {**later, "name": "Changed"}))
        choose(update)  # Only the exact high-water version can be installed again.
        consent(True)
        wait(lambda: button(h, 35006))
        assert installed(root)[app] == later["version"] and not record(root, app)["enabled"]
        assert local_state()["grants"] == ["storage.writeText"]
        post(h, 273, 35007, 0)
        confirm_action(True)
        wait(lambda: app not in installed(root))
        assert read(settings)["web.count"] == "false" and not local_state()["grants"]
        reject(current)
        choose(update)
        wait(lambda: button(h, 35002))
        snapshot(h, folder / "offline-reinstall.png")
        consent(False)
        assert app not in installed(root) and read(settings)["web.count"] == "false"
        consent(True)
        wait(lambda: button(h, 35004))
        assert set(local_state()["grants"]) == set(later["capabilities"])
        press(h, 35008)
        press(h, 35100)
        wait(lambda: "settings.read" not in local_state().get("grants", ["settings.read"]))
        press(h, 204)
        press(h, 35000)
        entry = root / "plugins" / app / "current" / "index.html"
        content = entry.read_bytes()
        entry.write_bytes(b"damaged page")
        reject(package("changed-repair.zbox", {**later, "name": "Changed"}))
        choose(update)
        wait(lambda: button(h, 35002))
        snapshot(h, folder / "offline-repair.png")
        consent(True)
        wait(lambda: button(h, 35004))
        assert entry.read_bytes() == content
        assert set(local_state()["grants"]) == set(later["capabilities"]) - {"settings.read"}
        assert expected.items() <= read(settings).items()
        print("PASS offline import, search, details, grants, settings, open, disable, update, restore, reinstall, repair", flush=True)


if __name__ == "__main__":
    args = arguments()
    build = args.build.resolve()
    exe = build / "zbox-host-validation.exe"
    catalog = read(build / "generated" / "product-catalog.json")
    ids = [app["id"] for app in catalog]
    versions = {app["id"]:app["version"] for app in catalog}
    folder = Path(tempfile.mkdtemp(prefix="market-flow-", dir=build))
    print("Artifacts:", folder, flush=True)
    if args.import_only:
        check_import()
        raise SystemExit(0)
    check_home_grid()
    if not args.home_only:
        fresh()
        if args.check_import:
            check_import()
        if args.legacy_host and args.legacy_full:
            upgrade(prepare_legacy(args, folder))
