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
 *     backups and renamed ones count too (gamedata/trophies/cheated_saves.txt),
 *   - the game's own data was changed: its two archives (levels, characters, scripts) are compared with the original
 *     ones, see kArchives; or the mods folder holds more than pictures. Both only when RecompLauncher started the game.
 *     Picture mods and the DLC are fine: they cannot make the game easier.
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
#  include <bcrypt.h>
#  pragma comment(lib, "bcrypt.lib")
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
#include <cstring>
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
extern void (*volatile g_fs_opened_fn)(const char* guest_path, const char* host_path);   /* ppu_fs.cpp */
extern const char* ppu_vfs_root;                                                /* the folder with PS3_GAME */
}

namespace {
const char* const kCheatedDir  = "gamedata/trophies";
const char* const kCheatedList = "gamedata/trophies/cheated_saves.txt";

std::atomic<bool> g_blocked{false};
std::atomic<const char*> g_why{nullptr};   /* what the Trophies page says */
std::mutex g_saves_mutex;
std::set<std::uint64_t> g_cheated_saves;   /* hashes of STATE files */

void block(const char* why, const char* for_player, const char* word = "cheats")
{
    if (g_blocked.exchange(true)) return;
    g_why.store(for_player);
    rl_ach_casual(word);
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
        if (g_cheated_saves.count(h)) block("this save was made after cheating", "This save was made after cheating: trophies are off");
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
        block("a debugger is attached", "A debugger is attached: trophies are off until the next start");
        return;
    }
    const HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return;
    PROCESSENTRY32W p;
    p.dwSize = sizeof p;
    bool found = false;
    for (BOOL ok = Process32FirstW(snap, &p); ok && !found; ok = Process32NextW(snap, &p)) found = is_cheat_program(p.szExeFile);
    CloseHandle(snap);
    if (found) block("a cheat program is running", "A cheat program is running: trophies are off until the next start");
}
#else
void look_for_cheat_programs() {}
#endif

/* ---- changed game files ------------------------------------------------------------------------------------------- */
/* The game copies its two archives from the disc to the PC at the first start and then plays from the copies, so what
 * counts is the file it really opens. Only versions listed here are judged; for the others the values are written to the
 * log, ready to be added. sha256 is what  certutil -hashfile <file> SHA256  shows; "" = only the size is compared. */
struct Archive { const char* title_id; const char* name; std::uint64_t size; const char* sha256; };
const Archive kArchives[] = {
    { "BCES00220", "infamous1.psarc_s", 290296005u, "6ad2be64b44316301e494e143623074cfa19a9ca323c32dc400a5530a659589e" },
    { "BCES00220", "infamous2.psarc_s", 688091311u, "9d284a7824961a3de8b28210d565cd44b0a3090daf1b24a83a82153ffeb0fef5" },
};

#ifdef _WIN32
bool sha256_file(const std::string& path, std::uint64_t* size, std::string* hex)
{
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE h = nullptr;
    unsigned char out[32] = {};
    bool ok = BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) >= 0 &&
              BCryptCreateHash(alg, &h, nullptr, 0, nullptr, 0, 0) >= 0;
    std::string buf(1u << 20, '\0');
    *size = 0;
    for (std::size_t n; ok && (n = std::fread(&buf[0], 1, buf.size(), f)) > 0;) {
        *size += n;
        ok = BCryptHashData(h, (PUCHAR)&buf[0], (ULONG)n, 0) >= 0;
    }
    ok = ok && !std::ferror(f) && BCryptFinishHash(h, out, sizeof out, 0) >= 0;
    if (h) BCryptDestroyHash(h);
    if (alg) BCryptCloseAlgorithmProvider(alg, 0);
    std::fclose(f);
    hex->clear();
    for (unsigned char c : out) { char t[3]; std::snprintf(t, sizeof t, "%02x", c); if (ok) *hex += t; }
    return ok;
}

/* the game's id from PS3_GAME/PARAM.SFO */
bool is_title(const char* id)
{
    if (!ppu_vfs_root) return false;
    std::FILE* f = std::fopen((std::string(ppu_vfs_root) + "/PS3_GAME/PARAM.SFO").c_str(), "rb");
    if (!f) return false;
    std::string s(65536, '\0');
    s.resize(std::fread(&s[0], 1, s.size(), f));
    std::fclose(f);
    return s.find(id) != std::string::npos;
}

void check_archive(const std::string& path, const std::string& name)
{
    SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_BEGIN);   /* the game's own reads come first */
    std::uint64_t size = 0;
    std::string hash;
    if (!sha256_file(path, &size, &hash)) { std::fprintf(stderr, "[ACH] %s could not be checked\n", name.c_str()); return; }
    for (const Archive& a : kArchives) {
        if (name != a.name || !is_title(a.title_id)) continue;
        if (size != a.size || (*a.sha256 && hash != a.sha256)) {
            std::fprintf(stderr, "[ACH] %s is not the original one: %llu bytes, sha256 %s\n", name.c_str(), (unsigned long long)size, hash.c_str());
            block("the game's files were changed", "The game files are modified: trophies are off", "mods");
        } else std::fprintf(stderr, "[ACH] %s: %s (sha256 %s)\n", name.c_str(), *a.sha256 ? "original" : "original size", hash.c_str());
        return;
    }
    std::fprintf(stderr, "[ACH] %s: not known for this version of the game, %llu bytes, sha256 %s\n", name.c_str(), (unsigned long long)size, hash.c_str());
}

void on_file_opened(const char* guest, const char* host)   /* the game's thread: only starts the check, once per file */
{
    const char* const name = std::strrchr(guest, '/');
    if (!name || !std::strstr(name, ".psarc_s")) return;
    static std::mutex m;
    static std::set<std::string> seen;
    {
        const std::lock_guard<std::mutex> lock(m);
        if (!seen.insert(host).second) return;
    }
    std::thread(check_archive, std::string(host), std::string(name + 1)).detach();
}

/* Only picture mods do something here (rsx_picmods.h). Game data or programs in the mods folder are meant to change the game. */
void look_for_other_mods()
{
    wchar_t exe[MAX_PATH];
    const DWORD n = GetModuleFileNameW(nullptr, exe, MAX_PATH);
    if (!n || n >= MAX_PATH) return;
    static const wchar_t* const kBad[] = { L".xpp", L".psarc", L".psarc_s", L".self", L".sprx", L".elf", L".dll", L".asi", L".exe", L".ct" };
    namespace fs = std::filesystem;
    fs::path dir = fs::path(exe).parent_path();
    for (int up = 0; up < 3; up++, dir = dir.parent_path()) {   /* where rsx_picmods.h looks */
        std::error_code ec;
        fs::recursive_directory_iterator it(dir / L"mods", fs::directory_options::skip_permission_denied, ec), end;
        for (int files = 0; !ec && it != end && files < 20000; it.increment(ec), files++) {
            std::error_code e2;
            if (it->is_directory(e2)) {   /* texture_patches/<pack>.xpp is a folder and fine; the game skips .folders */
                if (it.depth() >= 6 || it->path().filename().native()[0] == L'.') it.disable_recursion_pending();
                continue;
            }
            std::wstring x = it->path().extension().wstring();
            for (wchar_t& c : x) if (c >= L'A' && c <= L'Z') c = (wchar_t)(c + 32);
            for (const wchar_t* b : kBad) if (x == b) {
                block("the mods folder holds more than pictures", "A mod that is not just pictures is installed: trophies are off", "mods");
                return;
            }
        }
    }
}
#else
void on_file_opened(const char*, const char*) {}
void look_for_other_mods() {}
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
    if (is_set("MEMCMD")) block("the memory tool is on (MEMCMD)", "The memory tool is on: trophies are off");
    g_trophy_allow_fn = trophy_allowed;
    g_trophy_report_fn = on_trophy;
    g_savedata_done_fn = on_save_done;
    /* Nobody listens: no thread and no look at other programs, so the game costs what it did before. */
    if (!is_set("RL_SESSION") && !is_set("RL_ACH_TEST")) return;
    g_fs_opened_fn = on_file_opened;
    look_for_cheat_programs();
    look_for_other_mods();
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

extern "C" void infamous_ach_cheat(void) { block("a cheat was used", "Cheats were used: trophies are off until the next start"); }
extern "C" const char* infamous_ach_why(void) { return g_blocked.load() ? g_why.load() : nullptr; }
extern "C" int  infamous_ach_blocked(void) { return g_blocked.load() ? 1 : 0; }
