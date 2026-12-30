/* The Trophies page of the settings menu (F12): the game's 49 trophies, with what is unlocked and since when.
 *
 * Names and descriptions are the English ones of achievements_list.h. The icons come from TROPHY.TRP in the player's own
 * copy. What is unlocked comes from sceNpTrophy.c, so the page is right without RecompLauncher too.
 * The idea is from the Trophies page of SamiEnazi's infamous2-port; the code is written for this menu. */
#include "achievements.h"
#include "achievements_list.h"
#include "rsx_ui_trophies.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

extern "C" {
extern const char* ppu_vfs_root;                                        /* the folder with PS3_GAME */
int ps3_trophy_state(int trophy_id, unsigned long long* unlock_time);   /* sceNpTrophy.c */
}

namespace {
const char* const kPack = "/PS3_GAME/TROPDIR/NPWR00660_00/TROPHY.TRP";
constexpr int kCount = (int)(sizeof kAchievements / sizeof kAchievements[0]);

std::uint64_t be(const unsigned char* p, int n) { std::uint64_t v = 0; for (int i = 0; i < n; i++) v = v << 8 | p[i]; return v; }

/* one file of a TROPHY.TRP: a head of 64 bytes, then 64 bytes for each file (name, place, size; big-endian) */
std::string read_pack(const std::string& path, const char* want)
{
    std::string out;
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return out;
    unsigned char h[64];
    if (std::fread(h, 1, sizeof h, f) == sizeof h && be(h, 4) == 3701624064u) {   /* the file's mark */
        const std::uint64_t n = be(h + 16, 4);
        for (std::uint64_t i = 0; i < n && i < 512; i++) {
            if (std::fread(h, 1, sizeof h, f) != sizeof h) break;
            h[31] = 0;
            if (std::strcmp((const char*)h, want)) continue;
            const std::uint64_t at = be(h + 32, 8), size = be(h + 40, 8);
            if (size == 0 || size > 1000000u || at > 100000000u || std::fseek(f, (long)at, SEEK_SET)) break;
            out.resize((std::size_t)size);
            if (std::fread(&out[0], 1, out.size(), f) != out.size()) out.clear();
            break;
        }
    }
    std::fclose(f);
    return out;
}

int page_count() { return kCount; }

int page_get(int i, uiov_trophy* o)
{
    if (i < 0 || i >= kCount) return 0;
    const ach_entry& a = kAchievements[i];
    o->id = (int)a.id;
    o->grade = a.score > 75 ? 'G' : a.score > 30 ? 'S' : 'B';
    o->hidden = a.id >= 43 && a.id <= 46;   /* TROPCONF.SFM: hidden="yes" */
    o->when = 0;
    o->unlocked = ps3_trophy_state((int)a.id, &o->when) > 0;
    o->name = a.title;
    o->detail = a.description;
    return 1;
}

/* TROP001.PNG to TROP049.PNG, numbered like the trophies */
int page_icon(int i, unsigned char** png, std::size_t* size)
{
    if (i < 0 || i >= kCount || !ppu_vfs_root) return 0;
    char file[32];
    std::snprintf(file, sizeof file, "TROP%03u.PNG", kAchievements[i].id);
    const std::string s = read_pack(std::string(ppu_vfs_root) + kPack, file);
    if (s.empty()) return 0;
    *png = (unsigned char*)std::malloc(s.size());
    if (!*png) return 0;
    std::memcpy(*png, s.data(), s.size());
    *size = s.size();
    return 1;
}

const uiov_trophies_api kPage = { page_count, page_get, infamous_ach_why, page_icon };
} // namespace

extern "C" void infamous_trophies_page_install(void) { g_uiov_trophies = &kPage; }
