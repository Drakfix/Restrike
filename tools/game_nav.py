"""Closed-loop navigation helpers for tools/auto_route.py.

Reads Cole's position from the running game's guest memory (layout documented in
infamous-recomp/trainer.cpp), steers him between waypoints with SendInput, and aborts
as soon as a person touches the physical mouse or keyboard. Never writes game memory.
"""

import ctypes
import math
import struct
import subprocess
import threading
import time
from ctypes import wintypes

user32 = ctypes.WinDLL("user32", use_last_error=True)
kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)

PROCESS_NAME = "inFamousRecomp.exe"
# The same five pointers in each supported version (ps3recomp/include/game_addr.h).
PLAYER_SLOTS = {
    "EU": (0x0091032C, 0x007BA080, 0x007CCE30, 0x008F7400, 0x009136BC),
    "NPUA80480": (0x009104AC, 0x007BA200, 0x007CCFD0, 0x008F7580, 0x0091383C),
}
OFF_POS = 0x90
OFF_HEALTH_MAX = 0x750
TURN_PX = 3600 / (2 * math.pi)  # mouse counts per radian at Mouse Speed 100% (mouse_look.h)


class UserInput(RuntimeError):
    """A person used the mouse or keyboard."""


class InputGuard:
    """Flags physical input with low-level hooks; SendInput events carry the injected flag."""

    HOOKPROC = ctypes.WINFUNCTYPE(ctypes.c_ssize_t, ctypes.c_int, wintypes.WPARAM, wintypes.LPARAM)
    MOVES_PER_SEC = 25  # ignore a bumped desk

    def __init__(self):
        self.reason = None
        self._moves = []
        self._procs = (self.HOOKPROC(self._key), self.HOOKPROC(self._mouse))
        user32.SetWindowsHookExW.argtypes = [ctypes.c_int, self.HOOKPROC, wintypes.HINSTANCE, wintypes.DWORD]
        user32.SetWindowsHookExW.restype = ctypes.c_void_p
        user32.CallNextHookEx.argtypes = [ctypes.c_void_p, ctypes.c_int, wintypes.WPARAM, wintypes.LPARAM]
        user32.CallNextHookEx.restype = ctypes.c_ssize_t
        threading.Thread(target=self._pump, daemon=True).start()

    def _pump(self):
        user32.SetWindowsHookExW(13, self._procs[0], None, 0)  # WH_KEYBOARD_LL
        user32.SetWindowsHookExW(14, self._procs[1], None, 0)  # WH_MOUSE_LL
        msg = wintypes.MSG()
        while user32.GetMessageW(ctypes.byref(msg), None, 0, 0) > 0:
            pass

    def _key(self, code, wparam, lparam):
        if code >= 0 and not ctypes.cast(lparam, ctypes.POINTER(wintypes.DWORD))[2] & 0x10:
            self.reason = self.reason or "keyboard"
        return user32.CallNextHookEx(None, code, wparam, lparam)

    def _mouse(self, code, wparam, lparam):
        if code >= 0 and not ctypes.cast(lparam, ctypes.POINTER(wintypes.DWORD))[3] & 3:
            now = time.time()
            self._moves = [t for t in self._moves if now - t < 1.0] + [now]
            if wparam != 0x200 or len(self._moves) > self.MOVES_PER_SEC:
                self.reason = self.reason or "mouse"
        return user32.CallNextHookEx(None, code, wparam, lparam)

    def check(self):
        if self.reason:
            raise UserInput(f"stopped: someone used the {self.reason}")

    def sleep(self, seconds):
        end = time.time() + seconds
        while True:
            self.check()
            left = end - time.time()
            if left <= 0:
                return
            time.sleep(min(0.02, left))


class _MBI(ctypes.Structure):
    _fields_ = [("BaseAddress", ctypes.c_uint64), ("AllocationBase", ctypes.c_uint64),
                ("AllocationProtect", wintypes.DWORD), ("PartitionId", wintypes.WORD),
                ("RegionSize", ctypes.c_uint64), ("State", wintypes.DWORD),
                ("Protect", wintypes.DWORD), ("Type", wintypes.DWORD)]


class GameMemory:
    """Read-only view of the big-endian PS3 address space."""

    def __init__(self):
        listing = subprocess.run(["tasklist", "/fi", f"imagename eq {PROCESS_NAME}", "/fo", "csv", "/nh"],
                                 capture_output=True, text=True, check=False).stdout
        if PROCESS_NAME.lower() not in listing.lower():
            raise RuntimeError(f"{PROCESS_NAME} is not running")
        kernel32.OpenProcess.restype = wintypes.HANDLE
        self._handle = wintypes.HANDLE(kernel32.OpenProcess(0x0410, False, int(listing.split('","')[1])))
        self._base = 0
        self._slots = None
        address, info, seen = 0, _MBI(), set()
        while kernel32.VirtualQueryEx(self._handle, ctypes.c_void_p(address), ctypes.byref(info), ctypes.sizeof(info)):
            if info.AllocationBase and info.AllocationBase not in seen:
                seen.add(info.AllocationBase)
                self._base = info.AllocationBase
                for self._slots in PLAYER_SLOTS.values():
                    if self.player():
                        return
            address = info.BaseAddress + info.RegionSize
        raise RuntimeError("Cole was not found in game memory")

    def read(self, address, size):
        buffer = ctypes.create_string_buffer(size)
        if not kernel32.ReadProcessMemory(self._handle, ctypes.c_void_p(self._base + address), buffer,
                                          ctypes.c_size_t(size), None):
            raise OSError(f"cannot read guest address {address:#x}")
        return buffer.raw

    def floats(self, address, count):
        return struct.unpack(f">{count}f", self.read(address, 4 * count))

    def player(self):
        """Cole's object (majority of the known pointers), or 0 while he is not loaded."""
        try:
            slots = [struct.unpack(">I", self.read(a, 4))[0] for a in self._slots]
            best = max(set(slots), key=slots.count)
            if slots.count(best) < 3 or not 0x10000 < best < 0xC0000000:
                return 0
            x, y, z, w = self.floats(best + OFF_POS, 4)
            return best if w == 1.0 and all(map(math.isfinite, (x, y, z))) else 0
        except OSError:
            return 0

    def position(self):
        obj = self.player()
        return self.floats(obj + OFF_POS, 3) if obj else None

    def health(self):
        obj = self.player()
        return self.floats(obj + OFF_HEALTH_MAX, 2)[::-1] if obj else (0.0, 0.0)


def wrap(angle):
    return (angle + math.pi) % (2 * math.pi) - math.pi


class Navigator:
    """Runs Cole to waypoints. The camera yaw is tracked from our own mouse input and trued
    up against his motion, because motion alone lags the camera and makes him weave."""

    def __init__(self, memory, guard, keys, key_event, mouse_move, tap, fps=lambda: 60.0):
        self.memory, self.guard = memory, guard
        self.keys, self.key_event, self.mouse_move, self.tap = keys, key_event, mouse_move, tap
        self.fps = fps
        self.yaw = None
        self.hops = 0

    def turn(self, angle, max_step=0.25):
        """Turn the camera by angle radians (positive = left)."""
        while abs(angle) > 0.01:
            step = max(-max_step, min(max_step, angle))
            self.mouse_move(int(round(-step * TURN_PX)), 0, steps=4, step_delay=0.016)
            if self.yaw is not None:
                self.yaw = wrap(self.yaw + step)
            angle -= step
            self.guard.check()

    def run_to(self, x, y, tolerance=400, timeout=30):
        """True on arrival, False on timeout."""
        start = last_turn = last_hop = time.time()
        trail = []
        slow = max(1.0, 20.0 / max(self.fps(), 1.0))  # stretch the timers for CHECK runs at a few FPS
        for name in ("w", "shift"):
            self.key_event(self.keys[name], True)
        try:
            while time.time() - start < timeout:
                self.guard.check()
                now, pos = time.time(), self.memory.position()
                if pos is None:
                    self.guard.sleep(0.25)
                    continue
                if math.hypot(x - pos[0], y - pos[1]) < tolerance:
                    return True
                trail = [t for t in trail if now - t[0] < 0.8 * slow] + [(now, pos)]
                recent = [t for t in trail if now - t[0] < 0.25 * slow][0][1]
                moved = math.hypot(pos[0] - recent[0], pos[1] - recent[1])
                if moved > 60 and now - last_turn > 0.45 * slow:
                    motion = math.atan2(pos[1] - recent[1], pos[0] - recent[0])
                    self.yaw = motion if self.yaw is None else wrap(self.yaw + 0.3 * wrap(motion - self.yaw))
                if self.yaw is not None:
                    error = wrap(math.atan2(y - pos[1], x - pos[0]) - self.yaw)
                    if abs(error) > 0.05:
                        self.turn(error)
                        last_turn = time.time()
                oldest = trail[0]
                stuck = (now - oldest[0] > 0.6 * slow
                         and math.hypot(pos[0] - oldest[1][0], pos[1] - oldest[1][1]) < 80)
                if stuck and now - last_hop > 0.9 * slow:
                    self.hops += 1
                    last_hop = now
                    side = "a" if self.hops % 4 == 2 else "d" if self.hops % 4 == 0 else None
                    if side:
                        self.key_event(self.keys[side], True)
                    self.tap("space", 0.15 * slow)
                    if side:
                        self.guard.sleep(0.4)
                        self.key_event(self.keys[side], False)
                time.sleep(0.03)
            return False
        finally:
            for name in ("w", "shift", "a", "d"):
                self.key_event(self.keys[name], False)
