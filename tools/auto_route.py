"""Drive the scripted benchmark route through Bench inFamous.cmd.

Takes over the desktop mouse and keyboard with SendInput while the game runs, so
leave the PC alone until it finishes. Touching the mouse or keyboard aborts the capture,
releases held input and closes the game.

Routes (see BENCH_ROUTE.md, "Scripted route"), both resuming from Zeke's rooftop:
  street  (default) jump straight down to the avenue under the train line and run up and
          down it for street_sec seconds. Dense: traffic, pedestrians, 12-16k draws.
  plaza   the lighter route used for Phases 1-2c: drop behind the rooftop, face the
          heaviest of 8 headings and pan the camera.
  roam    from wherever the save resumes: run, jump and turn for street_sec seconds. For other
          districts and open places. The path differs from run to run, so it is no A/B route.
Then an explosion segment and WM_CLOSE. Arguments after the options are passed through
to Bench inFamous.cmd (none, --diag, --lanes, --lod 1.0|1.25|1.5, --check-fps-cap).

Usage: python -I tools/auto_route.py [--route street|plaza|roam] [--street-sec S] [--explosion-sec S] [-- launcher args]
"""

import argparse
import ctypes
import re
import subprocess
import sys
import time
from ctypes import wintypes
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))  # python -I drops the script folder
import game_nav  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent
LAUNCHER = "Bench inFamous.cmd"

user32 = ctypes.windll.user32

INPUT_MOUSE = 0
INPUT_KEYBOARD = 1
KEYEVENTF_KEYUP = 0x0002
MOUSEEVENTF_MOVE = 0x0001
MOUSEEVENTF_LEFTDOWN = 0x0002
MOUSEEVENTF_LEFTUP = 0x0004
MOUSEEVENTF_RIGHTDOWN = 0x0008
MOUSEEVENTF_RIGHTUP = 0x0010
WM_CLOSE = 0x0010
HEADINGS = 8
HEADING_PX = 200  # 8 x 200 px = one full turn at mouse speed 450
# Both ends of the avenue under the train line, in the traffic lane (world cm).
STREET_ENDS = ((-15982, -2695), (-9750, -7027))
STREET_MAX_Z = 300  # Cole is on the road or a car, not a roof

ULONG_PTR = ctypes.c_uint64 if ctypes.sizeof(ctypes.c_void_p) == 8 else ctypes.c_uint32


class MOUSEINPUT(ctypes.Structure):
    _fields_ = [("dx", wintypes.LONG), ("dy", wintypes.LONG), ("mouseData", wintypes.DWORD),
                ("dwFlags", wintypes.DWORD), ("time", wintypes.DWORD), ("dwExtraInfo", ULONG_PTR)]


class KEYBDINPUT(ctypes.Structure):
    _fields_ = [("wVk", wintypes.WORD), ("wScan", wintypes.WORD), ("dwFlags", wintypes.DWORD),
                ("time", wintypes.DWORD), ("dwExtraInfo", ULONG_PTR)]


class HARDWAREINPUT(ctypes.Structure):
    _fields_ = [("uMsg", wintypes.DWORD), ("wParamL", wintypes.WORD), ("wParamH", wintypes.WORD)]


class _INPUT_UNION(ctypes.Union):
    _fields_ = [("mi", MOUSEINPUT), ("ki", KEYBDINPUT), ("hi", HARDWAREINPUT)]


class INPUT(ctypes.Structure):
    _anonymous_ = ("_u",)
    _fields_ = [("type", wintypes.DWORD), ("_u", _INPUT_UNION)]


VK = {"space": 0x20, "shift": 0x10, "w": 0x57, "a": 0x41, "d": 0x44, "f": 0x46, "r": 0x52}
_held_keys = set()
_held_buttons = set()


def _send(inp):
    user32.SendInput(1, ctypes.byref(inp), ctypes.sizeof(INPUT))


def key_event(vk, down=True):
    scan = user32.MapVirtualKeyW(vk, 0)
    _send(INPUT(type=INPUT_KEYBOARD, ki=KEYBDINPUT(wVk=vk, wScan=scan, dwFlags=0 if down else KEYEVENTF_KEYUP)))
    (_held_keys.add if down else _held_keys.discard)(vk)


def mouse_btn(btn, down=True):
    if btn == "left":
        flag = MOUSEEVENTF_LEFTDOWN if down else MOUSEEVENTF_LEFTUP
    else:
        flag = MOUSEEVENTF_RIGHTDOWN if down else MOUSEEVENTF_RIGHTUP
    _send(INPUT(type=INPUT_MOUSE, mi=MOUSEINPUT(dwFlags=flag)))
    (_held_buttons.add if down else _held_buttons.discard)(btn)


def release_all():
    for vk in list(_held_keys):
        key_event(vk, False)
    for btn in list(_held_buttons):
        mouse_btn(btn, False)


def tap(name, hold_sec=0.15):
    key_event(VK[name], True)
    time.sleep(hold_sec)
    key_event(VK[name], False)


def hold(names, duration):
    vks = [VK[n] for n in names]
    for vk in vks:
        key_event(vk, True)
    time.sleep(duration)
    for vk in reversed(vks):
        key_event(vk, False)


def mouse_move(dx_total, dy_total=0, steps=25, step_delay=0.016):
    dx_acc = dy_acc = 0
    for i in range(1, steps + 1):
        dx = int(round(dx_total * i / steps - dx_acc))
        dy = int(round(dy_total * i / steps - dy_acc))
        dx_acc += dx
        dy_acc += dy
        if dx or dy:
            _send(INPUT(type=INPUT_MOUSE, mi=MOUSEINPUT(dx=dx, dy=dy, dwFlags=MOUSEEVENTF_MOVE)))
        time.sleep(step_delay)


def find_game_window():
    proc = ctypes.WINFUNCTYPE(ctypes.c_bool, wintypes.HWND, wintypes.LPARAM)
    found = []

    def cb(hwnd, _):
        if user32.IsWindowVisible(hwnd):
            buf = ctypes.create_unicode_buffer(256)
            user32.GetWindowTextW(hwnd, buf, 256)
            if buf.value.lower().startswith(("infamous (bces", "infamous (npua")):
                found.append((hwnd, buf.value))
        return True

    user32.EnumWindows(proc(cb), 0)
    return found[0] if found else (None, "")


def parse_title(title):
    fps = re.search(r"FPS:\s*([0-9.]+)", title)
    draws = re.search(r"draws:\s*(\d+)", title)
    return (float(fps.group(1)) if fps else 0.0), (int(draws.group(1)) if draws else 0)


def focus(hwnd):
    user32.ShowWindow(hwnd, 9)
    user32.SetForegroundWindow(hwnd)


def wait_for(predicate, timeout, what):
    deadline = time.time() + timeout
    while time.time() < deadline:
        result = predicate()
        if result:
            return result
        time.sleep(0.5)
    raise RuntimeError(f"Timed out waiting for {what}")


def drive_plaza(hwnd, opts, guard, log):
    # Off Zeke's rooftop: turn 180 degrees, run and jump to the lower roof, then drop to the street.
    mouse_move(800, 0, steps=40, step_delay=0.015)
    time.sleep(0.2)
    hold(["w", "shift"], 2.3)
    hold(["w", "space"], 0.4)
    time.sleep(1.5)
    mouse_move(120, 0, steps=12, step_delay=0.015)
    hold(["w", "shift"], 1.8)
    hold(["w", "space"], 0.4)
    time.sleep(2.0)

    if opts.heading is None:
        best_idx, best_draws = 0, -1
        for i in range(HEADINGS):
            fps, draws = parse_title(find_game_window()[1])
            log(f"scan heading {i}/{HEADINGS} -> FPS={fps:.1f} draws={draws}")
            if draws > best_draws:
                best_idx, best_draws = i, draws
            mouse_move(HEADING_PX, 0, steps=15, step_delay=0.015)
            time.sleep(0.4)
        heading = best_idx  # after the scan the camera is back at heading 0
    else:
        heading = opts.heading
    if heading:
        mouse_move(HEADING_PX * heading, 0, steps=15 * heading, step_delay=0.012)
        time.sleep(0.3)
    log(f"heading {heading}; starting {opts.street_sec}s street sweep ({find_game_window()[1]})")

    # Street sweep: camera pans right/left/center with a short strafe.
    t_end = time.time() + opts.street_sec
    cycle = 0
    while time.time() < t_end:
        guard.check()
        focus(hwnd)
        key_event(VK["d"], True)
        mouse_move(320, 0, steps=40, step_delay=0.02)
        key_event(VK["d"], False)
        time.sleep(0.4)
        key_event(VK["a"], True)
        mouse_move(-640, 0, steps=80, step_delay=0.02)
        key_event(VK["a"], False)
        time.sleep(0.4)
        mouse_move(320, 0, steps=40, step_delay=0.02)
        time.sleep(0.4)
        cycle += 1
        if cycle % 5 == 0:
            log(f"sweep {max(0, int(t_end - time.time()))}s left | {find_game_window()[1]}")


def drive_street(hwnd, opts, guard, log):
    nav = game_nav.Navigator(game_nav.GameMemory(), guard, VK, key_event, mouse_move, tap,
                             fps=lambda: parse_title(find_game_window()[1])[0])
    where = lambda: tuple(round(v) for v in nav.memory.position() or (0, 0, 0))

    # The spawn faces the gap in the fence. Jumping forward lands on the pavement of the avenue.
    # Position-driven, so it also works at the few FPS of a CHECK run.
    log(f"spawn {where()}")
    roof = where()[2]
    deadline = time.time() + 30
    key_event(VK["w"], True)
    guard.sleep(0.2)
    while where()[2] > STREET_MAX_Z and time.time() < deadline:
        if where()[2] > roof - 150:  # still on the roof
            tap("space", 0.5)
        guard.sleep(0.3)
    key_event(VK["w"], False)
    guard.sleep(1.5)
    if where()[2] > STREET_MAX_Z:
        raise RuntimeError(f"Cole did not reach the street: {where()}. Check that the save resumes on Zeke's rooftop.")
    log(f"landed {where()}; starting {opts.street_sec}s street run ({find_game_window()[1]})")

    t_end = time.time() + opts.street_sec
    leg = missed = 0
    while time.time() < t_end:
        focus(hwnd)
        arrived = nav.run_to(*STREET_ENDS[leg % 2], timeout=min(20, max(1, t_end - time.time())))
        missed += not arrived and time.time() < t_end
        leg += 1
        log(f"leg {leg} {'done' if arrived else 'cut'} at {where()} | hops {nav.hops} | health {nav.memory.health()[0]:.0f}"
            f" | {max(0, int(t_end - time.time()))}s left | {find_game_window()[1]}")
    if missed > 2:
        log(f"WARNING: {missed} legs timed out; compare this run's workload before using it")


def drive_roam(hwnd, opts, guard, log):
    memory = game_nav.GameMemory()
    log(f"spawn {tuple(round(v) for v in memory.position() or (0, 0, 0))}; roaming {opts.street_sec}s")
    t_end = time.time() + opts.street_sec
    last, turn, step = memory.position(), 1, 0
    for name in ("w", "shift"):
        key_event(VK[name], True)
    while time.time() < t_end:
        focus(hwnd)
        guard.sleep(1.2)
        tap("space", 0.25)
        guard.sleep(0.8)
        pos = memory.position()
        step += 1
        if pos and last and (pos[0] - last[0]) ** 2 + (pos[1] - last[1]) ** 2 < 250 ** 2:
            turn = -turn if step % 3 == 0 else turn
            mouse_move(turn * 500, 0, steps=20)  # blocked: turn away
        elif step % 6 == 0:
            mouse_move(turn * 230, 0, steps=20)  # look around, stay out in the open
        last = pos or last
        if step % 8 == 0:
            log(f"at {tuple(round(v) for v in last)} | {max(0, int(t_end - time.time()))}s left | {find_game_window()[1]}")
    for name in ("w", "shift"):
        key_event(VK[name], False)


def drive_one_session(run_idx, opts, guard):
    log = lambda msg: print(f"[auto] Run {run_idx}: {msg}", flush=True)
    log("waiting for game window...")
    hwnd, title = wait_for(lambda: (lambda w: w if w[0] else None)(find_game_window()), 90, "game window")
    log(f"window found: {title}")
    focus(hwnd)

    # BENCH_ROUTE.md asks for about 6 s at the main menu before run 2.
    guard.sleep(6.5 if run_idx == 2 else 3.0)
    log("tapping Space until the world loads...")
    last_tap = 0.0

    def loaded():
        nonlocal last_tap
        guard.check()
        _, t = find_game_window()
        if parse_title(t)[1] > 1000:
            return t
        if time.time() - last_tap > 4.0:  # the intro logos ignore the first taps
            focus(hwnd)
            tap("space", 0.2)
            last_tap = time.time()
        return None

    log(f"world loaded ({wait_for(loaded, 90, 'world load')})")
    guard.sleep(2.0)
    focus(hwnd)

    {"street": drive_street, "plaza": drive_plaza, "roam": drive_roam}[opts.route](hwnd, opts, guard, log)

    # Explosions: aim, grenade (R), shock blast (F) and bolts (LMB) at two fixed angles.
    log(f"starting {opts.explosion_sec}s explosion segment")
    e_end = time.time() + opts.explosion_sec
    mouse_btn("right", True)
    time.sleep(0.2)
    while time.time() < e_end:
        guard.check()
        tap("r", 0.1)
        time.sleep(0.35)
        mouse_btn("left", True)
        time.sleep(0.15)
        mouse_btn("left", False)
        mouse_move(140, 0, steps=12, step_delay=0.016)
        tap("f", 0.1)
        time.sleep(0.35)
        mouse_move(-140, 0, steps=12, step_delay=0.016)
    mouse_btn("right", False)

    log("sending WM_CLOSE...")
    hwnd, _ = find_game_window()
    if hwnd:
        user32.PostMessageW(hwnd, WM_CLOSE, 0, 0)
    wait_for(lambda: not find_game_window()[0], 45, "game window to close")
    log("exited cleanly.")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--route", choices=("street", "plaza", "roam"), default="street")
    parser.add_argument("--heading", type=int, choices=range(HEADINGS),
                        help="plaza only: fixed street heading (0-7). Default: scan and take the heading with the most draws.")
    parser.add_argument("--street-sec", type=int, default=185)
    parser.add_argument("--explosion-sec", type=int, default=25)
    opts, launcher_args = parser.parse_known_args()
    if launcher_args[:1] == ["--"]:
        launcher_args = launcher_args[1:]
    # bench_run.py captures one run for --lod and --check-fps-cap, two otherwise.
    runs = 1 if {"--lod", "--check-fps-cap", "--lanes"} & set(launcher_args) else 2

    cmd = ["cmd.exe", "/c", str(ROOT / LAUNCHER), *launcher_args]
    print(f"[auto] Launching: {' '.join(cmd)} ({runs} run(s)). Leave the mouse and keyboard alone.", flush=True)
    proc = subprocess.Popen(cmd, cwd=ROOT, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, text=True, bufsize=1)
    guard = game_nav.InputGuard()
    try:
        for run_idx in range(1, runs + 1):
            if run_idx > 1:
                time.sleep(4.0)  # let bench_run.py drain the log and prompt for Enter
                print("[auto] Sending Enter for run 2...", flush=True)
                proc.stdin.write("\n")
                proc.stdin.flush()
            drive_one_session(run_idx, opts, guard)
        time.sleep(6.0)  # analyzer, ZIP, then the launcher's pause
        try:
            proc.stdin.write("\n")
            proc.stdin.flush()
        except OSError:
            pass
        out, _ = proc.communicate(timeout=120)
        print("[auto] Launcher output:\n" + out, flush=True)
        return proc.returncode
    except BaseException as exc:
        print(f"[auto] ERROR: {exc!r}", flush=True)
        release_all()
        hwnd, _ = find_game_window()
        if hwnd:
            user32.PostMessageW(hwnd, WM_CLOSE, 0, 0)
        proc.kill()
        return 1
    finally:
        release_all()


if __name__ == "__main__":
    sys.exit(main())
