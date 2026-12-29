"""Tests for Steps 5 and 6 of handoff 002: Save/Load list building and loading older autosaves."""

import unittest

from test_savedata_io import compile_and_run_c

C_LIST_HARNESS = r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ps3emu/guest_call.h"
#include "cellSaveData.h"

/* Minimal runtime shims so cellSaveData.c can be included directly. */
uint8_t* vm_base = NULL;
uint32_t ppu_vm_size = 0x00200000u;
uint32_t g_ww_lo = 0, g_ww_hi = 0;
int g_resv_store_active = 0;
void ps3_ww_report_inline(uint32_t a, uint64_t v, int w) { (void)a; (void)v; (void)w; }
int spu_coh_is_reserved(uint32_t a) { (void)a; return 0; }
void spu_lockline_lock(void) {}
void spu_coh_notify_write(uint32_t a) { (void)a; }
void spu_lockline_unlock(void) {}
void ppu_resv_break_store(uint64_t a) { (void)a; }
ps3_guest_caller_fn g_ps3_guest_caller = NULL;
struct ppu_context;
void ps3_hle_register_ctx(uint32_t nid, const char* name, void (*fn)(struct ppu_context*))
{ (void)nid; (void)name; (void)fn; }

static int g_mock_avail = 0;
static int g_mock_closing = 0;
static int g_mock_result = -1;
static int g_mock_closed_calls = 0;
int uiov_dialog_available(void) { return g_mock_avail; }
void uiov_dialog_open(const char* msg, int kind, int default_no) { (void)msg; (void)kind; (void)default_no; }
int uiov_dialog_result(void) { return 0; }
void uiov_dialog_close(void) {}
unsigned long long uiov_last_draw_ms(void) { return 1; }
int uiov_is_closing(void) { return g_mock_closing; }
struct uiov_save_row;
static int g_mock_index = -1;
void uiov_saves_open(int is_save, const struct uiov_save_row* rows, int count, int initial_sel)
{ (void)is_save; (void)rows; (void)count; (void)initial_sel; }
int uiov_saves_result(int* out_index) { if (out_index) *out_index = g_mock_index; return g_mock_result; }
void uiov_saves_close(void) { g_mock_closed_calls++; }

#include "cellSaveData.c"

#define EA_SCRATCH   0x00100000u
#define EA_SETBUF    0x00010100u
#define EA_FILENAME  0x00012200u
#define EA_FILEBUF   0x00013000u
#define OPD_STAT     0x00003001u
#define OPD_FILE     0x00003002u

static char g_seen_dir[64];
static char g_seen_subtitle[128];
static char g_seen_state[256];
static int  g_file_step = 0;

static void guest_load_cb(uint32_t opd,
                          uint64_t r3, uint64_t r4, uint64_t r5,
                          uint64_t r6, uint64_t r7, uint64_t r8,
                          uint64_t r9, uint64_t r10)
{
    (void)r6; (void)r7; (void)r8; (void)r9; (void)r10;
    uint32_t cb_ea = (uint32_t)r3;
    uint32_t get_ea = (uint32_t)r4;
    uint32_t set_ea = (uint32_t)r5;

    if (opd == OPD_STAT) {
        g_file_step = 0;
        memset(g_seen_dir, 0, sizeof(g_seen_dir));
        memcpy(g_seen_dir, vm_base + get_ea + 32, CELL_SAVEDATA_DIRNAME_SIZE - 1);
        memset(g_seen_subtitle, 0, sizeof(g_seen_subtitle));
        memcpy(g_seen_subtitle, vm_base + get_ea + 64 + 128, CELL_SAVEDATA_SYSP_SUBTITLE_SIZE - 1);
        vm_write32(cb_ea + 0, CELL_SAVEDATA_CBRESULT_OK_NEXT);
    } else if (opd == OPD_FILE) {
        if (g_file_step == 0) {
            memset(vm_base + EA_FILEBUF, 0, sizeof(g_seen_state));
            strcpy((char*)(vm_base + EA_FILENAME), "STATE");
            vm_write32(set_ea + 0, CELL_SAVEDATA_FILEOP_READ);
            vm_write32(set_ea + 8, CELL_SAVEDATA_FILETYPE_NORMALFILE);
            vm_write32(set_ea + 28, EA_FILENAME);
            vm_write32(set_ea + 32, 0);
            vm_write32(set_ea + 36, sizeof(g_seen_state) - 1);
            vm_write32(set_ea + 40, sizeof(g_seen_state) - 1);
            vm_write32(set_ea + 44, EA_FILEBUF);
            vm_write32(cb_ea + 0, CELL_SAVEDATA_CBRESULT_OK_NEXT);
            g_file_step = 1;
        } else {
            u32 got = vm_read32(get_ea + 0);
            memset(g_seen_state, 0, sizeof(g_seen_state));
            if (got < sizeof(g_seen_state))
                memcpy(g_seen_state, vm_base + EA_FILEBUF, got);
            vm_write32(cb_ea + 0, CELL_SAVEDATA_CBRESULT_OK_LAST);
        }
    } else {
        assert(0);
    }
}

static void make_save(const char* dir, const char* subtitle, const char* detail, const char* state_data)
{
    sdb_ensure_dirs(dir);
    char sp[1024];
    assert(savedata_join_path(sp, sizeof(sp), dir, "STATE") == 0);
    FILE* f = fopen(sp, "wb");
    assert(f != NULL);
    assert(fwrite(state_data, 1, strlen(state_data), f) == strlen(state_data));
    fclose(f);

    CellSaveDataSystemFileParam p;
    memset(&p, 0, sizeof(p));
    strncpy(p.title, "inFamous", sizeof(p.title) - 1);
    strncpy(p.subTitle, subtitle, sizeof(p.subTitle) - 1);
    strncpy(p.detail, detail, sizeof(p.detail) - 1);
    assert(savedata_write_param_sfo(dir, &p) == 0);
}

int main(int argc, char** argv)
{
    assert(argc == 2);
    const char* root = argv[1];
    char saves_dir[1024], backups_dir[1024], p[1024];
    assert(savedata_join_path(saves_dir, sizeof(saves_dir), root, "savedata") == 0);
    assert(savedata_join_path(backups_dir, sizeof(backups_dir), root, "save-backups") == 0);
    sdb_ensure_dirs(saves_dir);
    sdb_ensure_dirs(backups_dir);

    /* 1. Free places + incomplete slot + damaged PARAM.SFO */
    assert(savedata_join_path(p, sizeof(p), saves_dir, "BLES00000_INFAMOUS_1") == 0);
    make_save(p, "12. The Rescue", "Reputation: Champion\nCompletion: 13%\nPowers: 21", "MAN1");

    /* Slot 2 is incomplete (PARAM.SFO only, no STATE): must be Empty! */
    assert(savedata_join_path(p, sizeof(p), saves_dir, "BLES00000_INFAMOUS_2") == 0);
    sdb_ensure_dirs(p);
    {
        CellSaveDataSystemFileParam sp;
        memset(&sp, 0, sizeof(sp));
        strcpy(sp.subTitle, "99. Incomplete");
        assert(savedata_write_param_sfo(p, &sp) == 0);
    }

    /* Slot 5 has non-empty STATE and damaged PARAM.SFO (garbage, no SUB_TITLE): Unreadable! */
    assert(savedata_join_path(p, sizeof(p), saves_dir, "BLES00000_INFAMOUS_5") == 0);
    sdb_ensure_dirs(p);
    {
        char stp[1024], sfp[1024];
        assert(savedata_join_path(stp, sizeof(stp), p, "STATE") == 0);
        assert(savedata_join_path(sfp, sizeof(sfp), p, "PARAM.SFO") == 0);
        FILE* f = fopen(stp, "wb"); assert(f); fputs("DAMAGED_SLOT_STATE", f); fclose(f);
        f = fopen(sfp, "wb"); assert(f); fputs("CORRUPT_HEADER_ONLY\n", f); fclose(f);
    }

    static uiov_save_row rows[UIOV_SAVES_MAX_ROWS];
    int init_sel = -1;
    int n = savedata_build_save_rows(saves_dir, "BLES00000_INFAMOUS_", 0, rows, UIOV_SAVES_MAX_ROWS, &init_sel);
    /* New Save (slot 2: the first free one, an incomplete save counts as free), the heading, the two used ones */
    assert(n == 4);
    assert(rows[0].kind == UIOV_SV_EMPTY);
    assert(strcmp(rows[0].mission, "New Save") == 0 && strcmp(rows[0].name, "Save 2") == 0);
    assert(strcmp(rows[0].dir_name, "BLES00000_INFAMOUS_2") == 0);
    assert(init_sel == 0);
    assert(rows[1].kind == UIOV_SV_HEADER && strcmp(rows[1].name, "Your Saves") == 0 && strcmp(rows[1].completion, "2 of 9") == 0);
    {
        int a = strcmp(rows[2].name, "Save 1") == 0 ? 2 : 3, b = 5 - a;
        assert(rows[a].kind == UIOV_SV_SAVE);
        assert(strcmp(rows[a].mission, "The Rescue") == 0);
        assert(strcmp(rows[a].reputation, "Reputation: Champion") == 0);
        assert(strcmp(rows[a].completion, "Completion: 13%") == 0);
        assert(strcmp(rows[a].detail, "Reputation: Champion\nCompletion: 13%\nPowers: 21") == 0);
        assert(strcmp(rows[a].confirm, "Overwrite Save 1?") == 0);
        /* Slot 5 (damaged PARAM.SFO) is Unreadable and CAN be overwritten, but never as a new save. */
        assert(rows[b].kind == UIOV_SV_UNREADABLE);
        assert(strcmp(rows[b].mission, "Unreadable") == 0);
        assert(strcmp(rows[b].confirm, "Overwrite Save 5?") == 0);
        /* The manual slot last used in this session is chosen first. */
        n = savedata_build_save_rows(saves_dir, "BLES00000_INFAMOUS_", 1, rows, UIOV_SAVES_MAX_ROWS, &init_sel);
        assert(n == 4 && init_sel == a);
    }
    n = savedata_build_save_rows(saves_dir, "BLES00000_INFAMOUS_", 4, rows, UIOV_SAVES_MAX_ROWS, &init_sel);
    assert(n == 4 && init_sel == 0);   /* that slot is free again */

    /* 2. All nine used */
    for (int s = 1; s <= 9; s++) {
        if (s == 5) continue; /* keep slot 5 damaged for Load Game check too */
        char dn[32], sub[64];
        snprintf(dn, sizeof(dn), "BLES00000_INFAMOUS_%d", s);
        snprintf(sub, sizeof(sub), "%d. Mission %d", s, s);
        assert(savedata_join_path(p, sizeof(p), saves_dir, dn) == 0);
        make_save(p, sub, "Reputation: Hero\nCompletion: 50%", "MAN_DATA");
    }
    n = savedata_build_save_rows(saves_dir, "BLES00000_INFAMOUS_", 0, rows, UIOV_SAVES_MAX_ROWS, &init_sel);
    assert(n == 10 && init_sel == 1);   /* no New Save: the heading, then all nine */
    assert(rows[0].kind == UIOV_SV_HEADER && strcmp(rows[0].completion, "9 of 9") == 0);
    for (int i = 1; i < 10; i++) {
        assert(rows[i].kind == (strcmp(rows[i].name, "Save 5") == 0 ? UIOV_SV_UNREADABLE : UIOV_SV_SAVE));
        assert(rows[i].confirm[0]);
    }

    /* 3. Load Game: live autosave + older game backup + launcher backup */
    char live_auto[1024], old_auto[1024], launcher_auto[1024];
    assert(savedata_join_path(live_auto, sizeof(live_auto), saves_dir, "BLES00000_INFAMOUS_0") == 0);
    make_save(live_auto, "(Autosave) 15. Live Mission", "Reputation: Hero\nCompletion: 60%", "LIVE_AUTO_STATE");

    assert(savedata_join_path(p, sizeof(p), backups_dir, "2026-06-01 10-00-00 (automatic)") == 0);
    assert(savedata_join_path(old_auto, sizeof(old_auto), p, "BLES00000_INFAMOUS_0") == 0);
    make_save(old_auto, "(Autosave) 10. Old Mission", "Reputation: Guardian\nCompletion: 40%", "OLD_AUTO_STATE");

    assert(savedata_join_path(p, sizeof(p), backups_dir, "2026-05-01 09-00-00") == 0);
    assert(savedata_join_path(launcher_auto, sizeof(launcher_auto), p, "BLES00000_INFAMOUS_0") == 0);
    make_save(launcher_auto, "(Autosave) 5. Launcher Backup", "Reputation: Thug\nCompletion: 15%", "LAUNCHER_AUTO_STATE");

    n = savedata_build_load_rows(saves_dir, backups_dir, "BLES00000_INFAMOUS_", rows, UIOV_SAVES_MAX_ROWS, &init_sel);
    /* Expect: Manual Saves header + 9 manuals + Autosaves header + 3 autosaves = 14 rows */
    assert(n == 14);
    assert(rows[0].kind == UIOV_SV_HEADER && strcmp(rows[0].name, "Manual Saves") == 0);
    assert(rows[10].kind == UIOV_SV_HEADER && strcmp(rows[10].name, "Autosaves") == 0);

    assert(strcmp(rows[0].completion, "9") == 0 && strcmp(rows[10].completion, "3") == 0);
    { int newest = 0; for (int i = 0; i < n; i++) { newest += rows[i].newest; if (rows[i].newest) assert(rows[i].kind == UIOV_SV_SAVE); } assert(newest == 1 && rows[init_sel].newest); }

    /* Damaged slot 5 appears in Load Game as Unreadable (cannot be loaded). */
    int found_unreadable = 0;
    int old_idx = -1;
    int found_launcher = 0;
    for (int i = 0; i < n; i++) {
        if (strcmp(rows[i].dir_name, "BLES00000_INFAMOUS_5") == 0) {
            assert(rows[i].kind == UIOV_SV_UNREADABLE);
            assert(strcmp(rows[i].mission, "Unreadable") == 0);
            found_unreadable = 1;
        }
        if (strcmp(rows[i].mission, "Old Mission") == 0) old_idx = i;
        if (strcmp(rows[i].mission, "Launcher Backup") == 0) found_launcher = 1;
    }
    assert(found_unreadable == 1);
    assert(old_idx >= 0);
    assert(found_launcher == 1);
    assert(strcmp(rows[old_idx].dir_name, "BLES00000_INFAMOUS_0") == 0);
    assert(rows[old_idx].read_path[0] != '\0');

    /* 4. Step 6: Load the older autosave via savedata_execute_ex:
     *    game sees BLES00000_INFAMOUS_0, reads OLD_AUTO_STATE, and live savedata is untouched. */
    vm_base = (uint8_t*)calloc(1, 0x00200000u);
    assert(vm_base != NULL);
    g_ps3_guest_caller = guest_load_cb;
    assert(cellSaveData_set_scratch_region(EA_SCRATCH, 0x00020000u) == CELL_OK);
    vm_write32(EA_SETBUF + 0, 10);
    vm_write32(EA_SETBUF + 4, 16);

    s32 rc = savedata_execute_ex(rows[old_idx].dir_name, rows[old_idx].read_path, 0,
                                 (CellSaveDataSetBuf*)(uintptr_t)EA_SETBUF,
                                 (CellSaveDataStatCallback)(uintptr_t)OPD_STAT,
                                 (CellSaveDataFileCallback)(uintptr_t)OPD_FILE,
                                 NULL);
    assert(rc == CELL_OK);
    assert(strcmp(g_seen_dir, "BLES00000_INFAMOUS_0") == 0);
    assert(strcmp(g_seen_subtitle, "(Autosave) 10. Old Mission") == 0);
    assert(strcmp(g_seen_state, "OLD_AUTO_STATE") == 0);

    /* Live autosave in savedata must be completely untouched. */
    {
        char live_state[1024];
        char buf[64] = { 0 };
        assert(savedata_join_path(live_state, sizeof(live_state), live_auto, "STATE") == 0);
        FILE* f = fopen(live_state, "rb");
        assert(f != NULL);
        size_t got = fread(buf, 1, sizeof(buf) - 1, f);
        fclose(f);
        buf[got] = '\0';
        assert(strcmp(buf, "LIVE_AUTO_STATE") == 0);
    }

    /* The same older autosave in the list of the game's own menu (ps3_save_list_kept), never the live one. */
    {
        static ps3_save_info kept[64];
        save_root_init(); s_custom_save_root = 0; s_kept_root = backups_dir;
        strcpy(s_last_prefix, "BLES00000_INFAMOUS_");
        const int nk = ps3_save_list_kept(kept, 64); int seen = 0;
        assert(nk >= 1);
        for (int i = 0; i < nk; i++) {
            char q[1100]; assert(kept[i].dir[0] == '@');
            snprintf(q, sizeof q, "%s/%s/BLES00000_INFAMOUS_0", backups_dir, kept[i].dir + 1);
            assert(dir_has_save(q));
            if (strstr(kept[i].sub, "Old Mission")) seen = 1;
            assert(!strstr(q, saves_dir));
        }
        assert(seen);
        /* the longest name a backup has must survive being picked */
        char longest[64], name[48]; sdb_format_backup_name((time_t)1700000000, name, sizeof name);
        snprintf(longest, sizeof longest, "@%s", name); ps3_save_pick(longest, 0);
        assert(strcmp(s_pick, longest) == 0); ps3_save_pick(NULL, 0);
        s_custom_save_root = 1;
    }

    /* 5. Step 7: fallback conditions and never waiting forever when closing */
    g_mock_avail = 0; g_mock_closing = 0;
    assert(savedata_use_list("BLES00000_INFAMOUS_") == 0);
    g_mock_avail = 1; g_mock_closing = 0;
    assert(savedata_use_list("BLES00000_INFAMOUS_") == 1);
    g_mock_closing = 1;
    assert(savedata_use_list("BLES00000_INFAMOUS_") == 0);
    /* If window starts closing while pick_from_list is waiting (result == 0), it exits at once. */
    g_mock_result = 0; g_mock_closed_calls = 0;
    assert(savedata_pick_from_list(0, rows, 1, 0, NULL) == 0);
    assert(g_mock_closed_calls == 1);
    g_mock_closing = 0;
    /* The player's answer reaches the caller: picked and delete are told apart, with the row. */
    { static uiov_save_row got; g_mock_index = 1;
      g_mock_result = 1; assert(savedata_pick_from_list(0, rows, 3, 0, &got) == 1 && strcmp(got.dir_name, rows[1].dir_name) == 0);
      g_mock_result = 2; assert(savedata_pick_from_list(0, rows, 3, 0, &got) == 2 && s_pick_index == 1);
      g_mock_result = -1; assert(savedata_pick_from_list(0, rows, 3, 0, &got) == 0); }
    /* Deleting moves the folder away with everything in it, and only a folder of the title. */
    {
        char gone[1024]; snprintf(s_save_root, sizeof s_save_root, "%s", saves_dir); strcpy(s_last_prefix, "BLES00000_INFAMOUS_");
        assert(savedata_join_path(gone, sizeof gone, saves_dir, "BLES00000_INFAMOUS_3") == 0 && dir_has_save(gone));
        assert(ps3_save_delete("../BLES00000_INFAMOUS_3") == 0 && ps3_save_delete("OTHER_1") == 0);
        assert(ps3_save_delete("BLES00000_INFAMOUS_3") == 1 && !dir_has_save(gone));
        char pat[1100], kept_at[1200]; snprintf(pat, sizeof pat, "%s_deleted/BLES00000_INFAMOUS_3_*", saves_dir);
        WIN32_FIND_DATAA fd; HANDLE h = FindFirstFileA(pat, &fd); assert(h != INVALID_HANDLE_VALUE); FindClose(h);
        snprintf(kept_at, sizeof kept_at, "%s_deleted/%s", saves_dir, fd.cFileName); assert(dir_has_save(kept_at));
        n = savedata_build_load_rows(saves_dir, backups_dir, "BLES00000_INFAMOUS_", rows, UIOV_SAVES_MAX_ROWS, &init_sel);
        assert(n == 13);
    }
#ifdef _WIN32
    _putenv_s("SAVE_LIST", "0");
#else
    setenv("SAVE_LIST", "0", 1);
#endif
    assert(savedata_use_list("BLES00000_INFAMOUS_") == 0);

    free(vm_base);
    printf("ALL LIST AND OLDER AUTOSAVE TESTS OK\n");
    return 0;
}
'''


class SaveDataListTest(unittest.TestCase):
    def test_list_rows_and_older_autosave_load(self):
        out = compile_and_run_c(
            self,
            C_LIST_HARNESS,
            [],
            ["{WORK}"],
            env={"SAVEDATA_ROOT": "{WORK}/savedata"},
        )
        self.assertIn("ALL LIST AND OLDER AUTOSAVE TESTS OK", out)


if __name__ == "__main__":
    unittest.main()
