"""Tests for Step 3 of handoff 002: archiving older autosaves and pruning."""

import unittest

from test_savedata_io import compile_and_run_c

C_BACKUP_HARNESS = r'''
#include "cellSaveData_backups.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void write_save(const char* slot_dir, const char* subtitle, const char* state_bytes, int mtime_offset_sec)
{
    sdb_ensure_dirs(slot_dir);
    char state_p[1024], sfo_p[1024], icon_p[1024];
    assert(savedata_join_path(state_p, sizeof(state_p), slot_dir, "STATE") == 0);
    assert(savedata_join_path(sfo_p, sizeof(sfo_p), slot_dir, "PARAM.SFO") == 0);
    assert(savedata_join_path(icon_p, sizeof(icon_p), slot_dir, "ICON0.PNG") == 0);

    FILE* f = fopen(state_p, "wb");
    assert(f != NULL);
    assert(fwrite(state_bytes, 1, strlen(state_bytes), f) == strlen(state_bytes));
    fclose(f);

    f = fopen(icon_p, "wb");
    assert(f != NULL);
    fclose(f);

    CellSaveDataSystemFileParam p;
    memset(&p, 0, sizeof(p));
    strncpy(p.title, "inFamous", sizeof(p.title) - 1);
    strncpy(p.subTitle, subtitle, sizeof(p.subTitle) - 1);
    strncpy(p.detail, "Reputation: Hero\nCompletion: 20%", sizeof(p.detail) - 1);
    assert(savedata_write_param_sfo(slot_dir, &p) == 0);

#ifdef _WIN32
    /* Spread timestamps cleanly across distinct seconds. */
    {
        HANDLE h = CreateFileA(sfo_p, FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE,
                               NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        assert(h != INVALID_HANDLE_VALUE);
        /* 2026-06-01 12:00:00 UTC + mtime_offset_sec */
        SYSTEMTIME st = { 2026, 6, 1, 1, 12, 0, 0, 0 };
        FILETIME ft;
        assert(SystemTimeToFileTime(&st, &ft));
        ULARGE_INTEGER ui;
        ui.LowPart = ft.dwLowDateTime;
        ui.HighPart = ft.dwHighDateTime;
        ui.QuadPart += (ULONGLONG)mtime_offset_sec * 10000000ULL;
        ft.dwLowDateTime = ui.LowPart;
        ft.dwHighDateTime = ui.HighPart;
        assert(SetFileTime(h, NULL, NULL, &ft));
        CloseHandle(h);
    }
#else
    (void)mtime_offset_sec;
#endif
}

static int count_dirs(const char* root, int require_marker)
{
    int n = 0;
#ifdef _WIN32
    char search[1024];
    assert(savedata_join_path(search, sizeof(search), root, "*") == 0);
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(search, &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
        if (fd.cFileName[0] == '.') continue;
        if (require_marker) {
            char bdir[1024], marker[1024];
            assert(savedata_join_path(bdir, sizeof(bdir), root, fd.cFileName) == 0);
            assert(savedata_join_path(marker, sizeof(marker), bdir, "made-by-game.txt") == 0);
            if (!sdb_path_exists(marker)) continue;
        }
        n++;
    } while (FindNextFileA(h, &fd));
    FindClose(h);
#else
    DIR* dp = opendir(root);
    if (!dp) return 0;
    struct dirent* de;
    while ((de = readdir(dp)) != NULL) {
        if (de->d_name[0] == '.') continue;
        if (require_marker) {
            char bdir[1024], marker[1024];
            assert(savedata_join_path(bdir, sizeof(bdir), root, de->d_name) == 0);
            assert(savedata_join_path(marker, sizeof(marker), bdir, "made-by-game.txt") == 0);
            if (!sdb_path_exists(marker)) continue;
        }
        n++;
    }
    closedir(dp);
#endif
    return n;
}

int main(int argc, char** argv)
{
    assert(argc == 2);
    const char* root = argv[1];
    char slot0[1024], backups[1024];
    assert(savedata_join_path(slot0, sizeof(slot0), root, "BLES00000_INFAMOUS_0") == 0);
    assert(savedata_join_path(backups, sizeof(backups), root, "save-backups") == 0);
    sdb_ensure_dirs(backups);

    /* Create a player backup and a launcher automatic backup (neither has made-by-game.txt). */
    char player_bk[1024], launcher_bk[1024];
    assert(savedata_join_path(player_bk, sizeof(player_bk), backups, "2020-01-01 00-00-01") == 0);
    assert(savedata_join_path(launcher_bk, sizeof(launcher_bk), backups, "2020-01-01 00-00-02 (automatic)") == 0);
    {
        char ps[1024], ls[1024];
        assert(savedata_join_path(ps, sizeof(ps), player_bk, "BLES00000_INFAMOUS_0") == 0);
        assert(savedata_join_path(ls, sizeof(ls), launcher_bk, "BLES00000_INFAMOUS_0") == 0);
        write_save(ps, "(Autosave) PlayerBackup", "PLAYER_STATE", 1);
        write_save(ls, "(Autosave) LauncherAuto", "LAUNCHER_STATE", 2);
    }

    /* Archive 12 distinct autosaves with limit = 10. */
    for (int i = 1; i <= 12; i++) {
        char sub[64], payload[64];
        snprintf(sub, sizeof(sub), "(Autosave) %d. Mission", i);
        snprintf(payload, sizeof(payload), "STATE_DATA_%02d", i);
        write_save(slot0, sub, payload, 100 + i * 10);
        assert(savedata_archive_autosave(slot0, "BLES00000_INFAMOUS_0", backups, 10) == 0);
    }

    /* Exactly 10 game-made backups remain, plus both non-game backups survive! */
    assert(count_dirs(backups, 1) == 10);
    assert(count_dirs(backups, 0) == 12);
    assert(sdb_path_exists(player_bk));
    assert(sdb_path_exists(launcher_bk));

    /* Verify the newest kept STATE is STATE_DATA_12 and oldest 2 (1 and 2) were pruned. */
    char newest_state[1024];
    assert(sdb_find_newest_kept_state(backups, "BLES00000_INFAMOUS_0", newest_state, sizeof(newest_state)));
    {
        char cur_state[1024];
        assert(savedata_join_path(cur_state, sizeof(cur_state), slot0, "STATE") == 0);
        assert(sdb_files_equal(cur_state, newest_state));
    }

    /* Archiving the exact same STATE again must NOT create a duplicate backup. */
    write_save(slot0, "(Autosave) 12. Mission Again", "STATE_DATA_12", 500);
    assert(savedata_archive_autosave(slot0, "BLES00000_INFAMOUS_0", backups, 10) == 0);
    assert(count_dirs(backups, 1) == 10);

    /* Even with a larger limit (20), identical STATE is still skipped (kept once). */
    assert(savedata_archive_autosave(slot0, "BLES00000_INFAMOUS_0", backups, 20) == 0);
    assert(count_dirs(backups, 1) == 10);

    /* No .unfinished-game left behind. */
    char unfinished[1024];
    assert(savedata_join_path(unfinished, sizeof(unfinished), backups, ".unfinished-game") == 0);
    assert(!sdb_path_exists(unfinished));

    printf("ALL BACKUP TESTS OK\n");
    return 0;
}
'''


class SaveDataBackupsTest(unittest.TestCase):
    def test_archive_pruning_and_dedup(self):
        out = compile_and_run_c(self, C_BACKUP_HARNESS, [], ["{WORK}"])
        self.assertIn("ALL BACKUP TESTS OK", out)


if __name__ == "__main__":
    unittest.main()
