/* Passes the game's own trophies on to RecompLauncher (Recomp Achievements, source "native", console "ps3").
 *
 * The game decides when a trophy is earned: it calls sceNpTrophyUnlockTrophy, sceNpTrophy.c saves it as before and
 * reports the trophy id here. Nothing is read from or written to the game's memory.
 * Without RecompLauncher (no RL_SESSION in the environment) every rl_ach_ call returns at once.
 *
 * CHEATS: once one is seen, no trophy is given until the next start, neither to RecompLauncher nor to
 * gamedata/trophies (what is saved there is reported at the next start). It counts as cheating when
 *   - anything in the cheats menu (F10) is used, or TRAINER_GOD / _ENERGY / _SPEED or MEMCMD is set,
 *   - a known cheat program runs next to the game, or a debugger is attached (looked at every 2 seconds, and only
 *     when RecompLauncher started the game: trophies earned without it never count as Ranked anyway),
 *   - a save made after cheating is loaded. Such saves are known by the hash of their STATE file, so copies,
 *     backups and renamed ones count too (gamedata/trophies/cheated_saves.txt).
 * Process names are only compared here, never stored or sent. A renamed or unknown program is not found.
 *
 * Testing without the launcher: RL_ACH_TEST=<list.json> writes every unlock to rl_achievements_test.log. */
#ifdef _WIN32
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>
#  include <tlhelp32.h>
#endif

#include "achievements.h"
#include "achievements_list.h"
#include "rl_achievements.h"
#include "ps3emu/ps3types.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <mutex>
#include <set>
#include <string>
#include <system_error>
#include <thread>

extern "C" {
extern void (*volatile g_trophy_report_fn)(s32 trophy_id, int earlier);         /* sceNpTrophy.c */
extern int  (*volatile g_trophy_allow_fn)(s32 trophy_id);                       /* sceNpTrophy.c */
extern void (*volatile g_savedata_done_fn)(const char* save_path, int is_save); /* cellSaveData.c */
}

namespace {
const char* const kCheatedDir  = "gamedata/trophies";
const char* const kCheatedList = "gamedata/trophies/cheated_saves.txt";

std::atomic<bool> g_blocked{false};
std::mutex g_saves_mutex;
std::set<std::uint64_t> g_cheated_saves;   /* hashes of STATE files */

void block(const char* why)
{
    if (g_blocked.exchange(true)) return;
    rl_ach_casual("cheats");
    std::fprintf(stderr, "[ACH] trophies are off until the next start: %s\n", why);
}

/* ---- trophies ---------------------------------------------------------------------------------------------------- */
int trophy_allowed(s32) { return g_blocked.load() ? 0 : 1; }

void on_trophy(s32 id, int earlier)
{
    if (id < 0) return;
    if (earlier) rl_ach_native_earlier((std::uint32_t)id);   /* already in gamedata/trophies: kept, never Ranked */
    else         rl_ach_native((std::uint32_t)id);
}

/* ---- saves ------------------------------------------------------------------------------------------------------- */
bool hash_state(const char* save_path, std::uint64_t* out)   /* FNV-1a, 64 bit */
{
    const std::string path = std::string(save_path) + "/STATE";
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    std::uint64_t h = 14695981039346656037ull;
    bool any = false;
    unsigned char buf[16384];
    for (std::size_t n; (n = std::fread(buf, 1, sizeof buf, f)) > 0;) {
        any = true;
        for (std::size_t i = 0; i < n; i++) { h ^= buf[i]; h *= 1099511628211ull; }
    }
    std::fclose(f);
    *out = h;
    return any;
}

void read_cheated_saves()
{
    std::FILE* f = std::fopen(kCheatedList, "r");
    if (!f) return;
    char line[64];
    while (std::fgets(line, sizeof line, f))
        if (const std::uint64_t h = std::strtoull(line, nullptr, 16)) g_cheated_saves.insert(h);
    std::fclose(f);
}

void on_save_done(const char* save_path, int is_save)
{
    if (!is_save) rl_ach_save_loaded();
    std::uint64_t h = 0;
    if (!save_path || (is_save && !g_blocked.load()) || !hash_state(save_path, &h)) return;
    const std::lock_guard<std::mutex> lock(g_saves_mutex);
    if (!is_save) {
        if (g_cheated_saves.count(h)) block("this save was made after cheating");
        return;
    }
    if (!g_cheated_saves.insert(h).second) return;
    std::error_code ec;
    std::filesystem::create_directories(kCheatedDir, ec);
    if (std::FILE* f = std::fopen(kCheatedList, "a")) {
        std::fprintf(f, "%016llx\n", (unsigned long long)h);
        std::fclose(f);
    }
}

/* ---- programs next to the game ----------------------------------------------------------------------------------- */
#ifdef _WIN32
bool is_cheat_program(const wchar_t* exe)
{
    std::wstring n(exe);
    for (wchar_t& c : n) if (c >= L'A' && c <= L'Z') c = (wchar_t)(c + 32);
    static const wchar_t* const kPart[] = { L"cheatengine", L"cheat engine", L"artmoney", L"wemod", L"plitch", L"squalr", L"x64dbg" };
    for (const wchar_t* p : kPart) if (n.find(p) != std::wstring::npos) return true;
    if (n == L"wand.exe" || n == L"tsearch.exe") return true;   /* Wand: WeMod's newer name */
    const std::wstring end = L"trainer.exe";                    /* "... Plus 8 Trainer.exe" */
    return n.size() >= end.size() && n.compare(n.size() - end.size(), end.size(), end) == 0;
}

void look_for_cheat_programs()
{
    BOOL remote = FALSE;
    if (IsDebuggerPresent() || (CheckRemoteDebuggerPresent(GetCurrentProcess(), &remote) && remote)) {
        block("a debugger is attached");
        return;
    }
    const HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return;
    PROCESSENTRY32W p;
    p.dwSize = sizeof p;
    bool found = false;
    for (BOOL ok = Process32FirstW(snap, &p); ok && !found; ok = Process32NextW(snap, &p)) found = is_cheat_program(p.szExeFile);
    CloseHandle(snap);
    if (found) block("a cheat program is running");
}
#else
void look_for_cheat_programs() {}
#endif

bool is_set(const char* name)
{
    const char* e = std::getenv(name);
    return e && *e;
}
} // namespace

extern "C" void infamous_ach_install(void)
{
    rl_ach_set_info("restrike", nullptr);   /* the id in RecompLauncher's catalog */
    for (const ach_entry& a : kAchievements) rl_ach_native_define(a.id, a.title, a.description, a.score);
    rl_ach_init("ps3", nullptr, nullptr);
    read_cheated_saves();
    if (is_set("MEMCMD")) block("the memory tool is on (MEMCMD)");
    g_trophy_allow_fn = trophy_allowed;
    g_trophy_report_fn = on_trophy;
    g_savedata_done_fn = on_save_done;
    /* Nobody listens: no thread and no look at other programs, so the game costs what it did before. */
    if (!is_set("RL_SESSION") && !is_set("RL_ACH_TEST")) return;
    look_for_cheat_programs();
    /* rl_ach_frame hears from the launcher and finds it again if the connection drops. A thread of its own, so
     * neither the pipe nor the list of programs holds up a frame. The library locks its queue. */
    std::thread([] {
        for (unsigned n = 1;; n++) {
            rl_ach_frame();
            if (n % 125 == 0 && !g_blocked.load()) look_for_cheat_programs();   /* about every 2 seconds */
            std::this_thread::sleep_for(std::chrono::milliseconds(16));
        }
    }).detach();
}

extern "C" void infamous_ach_cheat(void) { block("a cheat was used"); }
extern "C" int  infamous_ach_blocked(void) { return g_blocked.load() ? 1 : 0; }
