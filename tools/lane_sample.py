"""Sample what the SPU lane threads of one workload execute, from outside the game.

Briefly suspends each lane thread, reads its instruction pointer and the top of its stack, and
names them with the linker map of the running build. Diagnostics only: suspending the lanes
costs FPS, so never take benchmark numbers from a run while this is sampling.

Usage: python -I tools/lane_sample.py --log <bench-1.err.log> [--wid 6] [--seconds 90] [--hz 400]
"""

import argparse
import bisect
import collections
import ctypes
import json
import re
import struct
import subprocess
import time
from ctypes import wintypes
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
BUILD = ROOT / "infamous-recomp" / "build-install"
PROCESS_NAME = "inFamousRecomp.exe"
STACK_QWORDS = 96
# Where lanes sit while they have no job: parked, spinning or yielding.
IDLE_CALLERS = {"spurs_lane_worker", "spurs_kernel_thread", "spurs_lane_spin_us", "spurs_lane_run_chain",
                "v241a_lean", "v242a_lean_bit", "v242a_feat", "v242b_entry"}
kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
kernel32.OpenProcess.restype = kernel32.OpenThread.restype = wintypes.HANDLE
psapi = ctypes.WinDLL("psapi")


def load_map(path):
    """Sorted (rva, name) of every code symbol."""
    symbols = {}
    pattern = re.compile(r"^\s*0001:[0-9a-f]{8}\s+(\S+)\s+([0-9a-f]{16})\s")
    base = 0x140000000
    with path.open(encoding="utf-8", errors="replace") as lines:
        for line in lines:
            match = pattern.match(line)
            if match:
                symbols.setdefault(int(match[2], 16) - base, match[1])
    return sorted(symbols.items())


def data_symbol(path, name):
    match = re.search(rf"^\s*\d{{4}}:[0-9a-f]{{8}}\s+{name}\s+([0-9a-f]{{16}})\s",
                      path.read_text(encoding="utf-8", errors="replace"), re.M)
    if not match:
        raise RuntimeError(f"{name} is not in {path.name}")
    return int(match[1], 16) - 0x140000000


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--log", type=Path, required=True)
    parser.add_argument("--wid", type=int, default=6)
    parser.add_argument("--seconds", type=float, default=90)
    parser.add_argument("--hz", type=float, default=400)
    parser.add_argument("--top", type=int, default=45)
    parser.add_argument("--hot", type=int, default=0, help="Also list hot instruction addresses for this many functions")
    parser.add_argument("--json", type=Path, help="Write every sampled instruction address (while waited) here")
    args = parser.parse_args()

    map_path = BUILD / "inFamousRecomp.map"
    symbols = load_map(map_path)
    starts = [rva for rva, _ in symbols]
    waiting_rva = data_symbol(map_path, "g_tw_wid_n") + 4 * args.wid

    listing = subprocess.run(["tasklist", "/fi", f"imagename eq {PROCESS_NAME}", "/fo", "csv", "/nh"],
                             capture_output=True, text=True, check=False).stdout
    process = wintypes.HANDLE(kernel32.OpenProcess(0x0410, False, int(listing.split('","')[1])))
    modules, needed = (ctypes.c_uint64 * 1)(), wintypes.DWORD()
    psapi.EnumProcessModules(process, modules, 8, ctypes.byref(needed))
    base = modules[0]
    tids = [int(t) for t in re.findall(rf"\[PCORE\] v97f (?:lane|kernel) w{args.wid} hosttid (\d+)",
                                       args.log.read_text(errors="replace"))]
    threads = [wintypes.HANDLE(kernel32.OpenThread(0x000A, False, tid)) for tid in dict.fromkeys(tids)]
    if not threads:
        raise SystemExit(f"No w{args.wid} lane threads in {args.log}")

    def read(address, size):
        data = ctypes.create_string_buffer(size)
        got = ctypes.c_size_t()
        kernel32.ReadProcessMemory(process, ctypes.c_void_p(address), data, ctypes.c_size_t(size), ctypes.byref(got))
        return data.raw[:got.value]

    def name(address):
        rva = address - base
        if not 0 <= rva <= starts[-1] + 0x10000:
            return None
        return symbols[bisect.bisect_right(starts, rva) - 1][1]

    raw = ctypes.create_string_buffer(1232 + 16)
    context = (ctypes.addressof(raw) + 15) & ~15
    offset = context - ctypes.addressof(raw)
    groups = collections.defaultdict(collections.Counter)   # "waited, N lanes" -> function
    modules_seen = collections.defaultdict(collections.Counter)
    system_via = collections.Counter()
    hot = collections.defaultdict(collections.Counter)      # function -> instruction RVA, while waited
    running = [collections.Counter(), collections.Counter()]
    end = time.time() + args.seconds
    while time.time() < end:
        tick = time.time()
        waited = int(struct.unpack("<i", read(base + waiting_rva, 4))[0] > 0)
        active = []
        for thread in threads:
            struct.pack_into("<I", raw, offset + 0x30, 0x100001)
            if kernel32.SuspendThread(thread) == 0xFFFFFFFF:
                continue
            ok = kernel32.GetThreadContext(thread, ctypes.c_void_p(context))
            rsp = struct.unpack_from("<Q", raw, offset + 0x98)[0]
            rip = struct.unpack_from("<Q", raw, offset + 0xF8)[0]
            here = name(rip) if ok else None
            stack = read(rsp, 8 * STACK_QWORDS) if ok and here is None else b""
            kernel32.ResumeThread(thread)
            if not ok:
                continue
            if here is None:   # asleep in a wait, or a runtime call such as memcpy
                # Stacks hold stale return addresses, so only the nearest game symbol is trusted.
                words = struct.unpack(f"<{len(stack) // 8}Q", stack[:len(stack) // 8 * 8])
                via = next((n for n in map(name, words) if n), "?")
                system_via[via] += 1
                if via in IDLE_CALLERS or "_spu_func_" in via:
                    continue
                here = f"(system dll) via {via}"
            elif here in IDLE_CALLERS:
                continue
            active.append(here)
            if waited:
                hot[here][rip - base] += 1
        running[waited][len(active)] += 1
        label = ("waited" if waited else "not waited") + (", 1 lane" if len(active) == 1 else ", 2+ lanes")
        for here in active:
            groups[label][here] += 1
            modules_seen[label][here.split("_rc_spu_func_")[0] if "_rc_spu_func_" in here else "runtime: " + here] += 1
        time.sleep(max(0.0, 1 / args.hz - (time.time() - tick)))

    print("system dll samples by nearest game symbol:", system_via.most_common(12))
    for waited, title in ((1, "main thread waiting"), (0, "not waiting")):
        ticks = sum(running[waited].values())
        print(f"active lanes, {title} ({ticks} ticks): "
              + ", ".join(f"{k}: {100 * v / max(1, ticks):.0f}%" for k, v in sorted(running[waited].items())))
    for label in sorted(groups, reverse=True):
        total = sum(groups[label].values())
        print(f"\n## {label}: {total} active samples")
        for title, counter, top in (("module", modules_seen[label], 12), ("function", groups[label], args.top)):
            print(f"{title} (% of active samples)")
            for key, count in counter.most_common(top):
                print(f"  {100 * count / total:6.2f}  {key}")
    if args.json:
        args.json.write_text(json.dumps({key: dict(value) for key, value in hot.items()}))
    if args.hot:
        print("\n## hottest instruction addresses while waited")
        for key in sorted(hot, key=lambda k: -sum(hot[k].values()))[:args.hot]:
            print(f"{key} ({sum(hot[key].values())}): "
                  + " ".join(f"{rva:x}:{count}" for rva, count in hot[key].most_common(12)))


if __name__ == "__main__":
    main()
