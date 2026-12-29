/*
 * ps3recomp - cellSaveData Save/Load list builder (steps 5 and 6)
 *
 * Builds the rows for the on-screen Save Game (slots 1..9) and Load Game
 * (Manual Saves + Autosaves, including older autosaves in save-backups) lists.
 */

#ifndef PS3RECOMP_CELL_SAVEDATA_LIST_H
#define PS3RECOMP_CELL_SAVEDATA_LIST_H

#include "cellSaveData_backups.h"
#include "../video/rsx_ui_saves.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static void svl_trim(char* s)
{
    if (!s) return;
    char* p = s;
    while (*p && isspace((unsigned char)*p)) p++;
    if (p != s) memmove(s, p, strlen(p) + 1);
    size_t len = strlen(s);
    while (len > 0 && isspace((unsigned char)s[len - 1])) s[--len] = '\0';
}

/* Strip leading "(Autosave) " (any language) and leading mission number "12. ". */
static void svl_clean_mission(const char* sub_title, char* out, size_t n)
{
    if (!out || n == 0) return;
    out[0] = '\0';
    if (!sub_title || !sub_title[0]) return;

    const char* p = sub_title;
    while (*p && isspace((unsigned char)*p)) p++;

    if (*p == '(') {
        const char* close = strstr(p, ") ");
        if (close) {
            p = close + 2;
            while (*p && isspace((unsigned char)*p)) p++;
        }
    }

    if (isdigit((unsigned char)*p)) {
        const char* d = p;
        while (*d && isdigit((unsigned char)*d)) d++;
        if (*d == '.') {
            d++;
            while (*d && isspace((unsigned char)*d)) d++;
            p = d;
        }
    }

    strncpy(out, p, n - 1);
    out[n - 1] = '\0';
    svl_trim(out);
}

/* Extract reputation (line 1) and completion (line 2) from DETAIL. */
static void svl_parse_detail(const char* detail, char* rep, size_t rep_n,
                             char* comp, size_t comp_n)
{
    if (rep && rep_n) rep[0] = '\0';
    if (comp && comp_n) comp[0] = '\0';
    if (!detail || !detail[0]) return;

    const char* p = detail;
    int line_idx = 0;
    while (*p && line_idx < 2) {
        const char* nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        char line[128];
        if (len >= sizeof(line)) len = sizeof(line) - 1;
        memcpy(line, p, len);
        line[len] = '\0';
        svl_trim(line);
        if (line[0]) {
            if (line_idx == 0 && rep && rep_n) {
                strncpy(rep, line, rep_n - 1);
                rep[rep_n - 1] = '\0';
            } else if (line_idx == 1 && comp && comp_n) {
                strncpy(comp, line, comp_n - 1);
                comp[comp_n - 1] = '\0';
            }
            line_idx++;
        }
        if (!nl) break;
        p = nl + 1;
    }
}

/* Format mtime in the player's local time zone, matching the launcher's style. */
static void svl_format_time(s64 mtime, char* out, size_t n)
{
    static const char* const MONTHS[12] = {
        "Jan", "Feb", "Mar", "Apr", "May", "Jun",
        "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"
    };
    if (!out || n == 0) return;
    out[0] = '\0';
    if (mtime <= 0) return;

    time_t t = (time_t)mtime;
    struct tm lt;
    memset(&lt, 0, sizeof(lt));
#ifdef _WIN32
    if (localtime_s(&lt, &t) != 0) return;
#else
    if (!localtime_r(&t, &lt)) return;
#endif
    if (lt.tm_mon < 0 || lt.tm_mon > 11) return;
    snprintf(out, n, "%d %s %04d, %02d:%02d",
             lt.tm_mday, MONTHS[lt.tm_mon], lt.tm_year + 1900,
             lt.tm_hour, lt.tm_min);
}

/* Inspect a single save folder on disk.
 * Returns:
 *   0 = empty / incomplete (no PARAM.SFO or no non-empty STATE)
 *   1 = readable complete save
 *  -1 = damaged PARAM.SFO (non-empty STATE and PARAM.SFO exist, but SUB_TITLE missing) */
static int svl_inspect_slot(const char* slot_path, const char* dir_name,
                            const char* display_name, const char* read_path,
                            uiov_save_row* out_row, s64* out_mtime)
{
    memset(out_row, 0, sizeof(*out_row));
    if (out_mtime) *out_mtime = 0;

    strncpy(out_row->name, display_name, sizeof(out_row->name) - 1);
    strncpy(out_row->dir_name, dir_name, sizeof(out_row->dir_name) - 1);
    if (read_path && read_path[0])
        strncpy(out_row->read_path, read_path, sizeof(out_row->read_path) - 1);

    char sfo_p[1024], state_p[1024];
    if (savedata_join_path(sfo_p, sizeof(sfo_p), slot_path, "PARAM.SFO") != 0 ||
        savedata_join_path(state_p, sizeof(state_p), slot_path, "STATE") != 0)
        return 0;

    SDB_STAT_T sfo_st, state_st;
    if (SDB_STAT(sfo_p, &sfo_st) != 0 || SDB_STAT(state_p, &state_st) != 0 ||
        state_st.st_size <= 0)
        return 0;

    s64 mt = (s64)sfo_st.st_mtime;
    if (out_mtime) *out_mtime = mt;
    svl_format_time(mt, out_row->when, sizeof(out_row->when));

    CellSaveDataSystemFileParam sp;
    savedata_read_param_sfo(slot_path, &sp);
    if (!sp.subTitle[0]) {
        out_row->kind = UIOV_SV_UNREADABLE;
        strncpy(out_row->mission, "Unreadable", sizeof(out_row->mission) - 1);
        return -1;
    }

    out_row->kind = UIOV_SV_SAVE;
    svl_clean_mission(sp.subTitle, out_row->mission, sizeof(out_row->mission));
    if (!out_row->mission[0])
        strncpy(out_row->mission, sp.subTitle, sizeof(out_row->mission) - 1);
    snprintf(out_row->detail, sizeof(out_row->detail), "%s", sp.detail);
    svl_parse_detail(sp.detail, out_row->reputation, sizeof(out_row->reputation),
                     out_row->completion, sizeof(out_row->completion));
    return 1;
}

typedef struct {
    uiov_save_row row;
    s64 mtime;
    char sort_key[256];
} SvlEntry;

static int svl_cmp_desc(const void* pa, const void* pb)
{
    const SvlEntry* a = (const SvlEntry*)pa;
    const SvlEntry* b = (const SvlEntry*)pb;
    if (a->mtime != b->mtime) return (b->mtime > a->mtime) - (b->mtime < a->mtime);
    return sdb_compare_names_desc(a->sort_key, b->sort_key);
}

static void svl_header(uiov_save_row* r, const char* name, int n, int of)
{
    memset(r, 0, sizeof(*r));
    r->kind = UIOV_SV_HEADER;
    strncpy(r->name, name, sizeof(r->name) - 1);
    if (of) snprintf(r->completion, sizeof(r->completion), "%d of %d", n, of);
    else snprintf(r->completion, sizeof(r->completion), "%d", n);
}

/* Build the Save Game rows: "New Save" (the first free slot, when there is one), then the used manual slots
 * under "Your Saves", newest first. A damaged save counts as used: it can be overwritten, but only when asked to.
 * last_manual_slot: 1..9 if a manual save was used in this session, else 0.
 * Sets *out_initial_sel to that slot, else to New Save, else to the newest save. */
static int savedata_build_save_rows(const char* save_root, const char* prefix,
                                    int last_manual_slot, uiov_save_row* rows,
                                    int max_rows, int* out_initial_sel)
{
    SvlEntry used[9];
    int n_used = 0, count = 0, init_sel = -1;
    for (int slot = 1; slot <= 9; slot++) {
        char dir_name[32], label[32], slot_path[1024];
        snprintf(dir_name, sizeof(dir_name), "%s%d", prefix, slot);
        snprintf(label, sizeof(label), "Save %d", slot);
        if (savedata_join_path(slot_path, sizeof(slot_path), save_root, dir_name) != 0)
            continue;

        SvlEntry* e = &used[n_used];
        if (svl_inspect_slot(slot_path, dir_name, label, "", &e->row, &e->mtime) != 0) {
            snprintf(e->row.confirm, sizeof(e->row.confirm), "Overwrite Save %d?", slot);
            snprintf(e->sort_key, sizeof(e->sort_key), "%s", dir_name);
            n_used++;
        } else if (count == 0 && max_rows > 0) {
            rows[0] = e->row;
            rows[0].kind = UIOV_SV_EMPTY;
            strncpy(rows[0].mission, "New Save", sizeof(rows[0].mission) - 1);
            count = 1;
        }
    }
    if (n_used > 1) qsort(used, (size_t)n_used, sizeof(used[0]), svl_cmp_desc);
    if (n_used > 0 && count < max_rows) {
        svl_header(&rows[count++], "Your Saves", n_used, 9);
        for (int i = 0; i < n_used && count < max_rows; i++) {
            const size_t len = strlen(used[i].row.dir_name);
            if (len && used[i].row.dir_name[len - 1] - '0' == last_manual_slot) init_sel = count;
            rows[count++] = used[i].row;
        }
    }
    if (init_sel < 0) init_sel = rows[0].kind == UIOV_SV_EMPTY || count < 2 ? 0 : 1;
    if (out_initial_sel) *out_initial_sel = init_sel;
    return count;
}

/* Build the Load Game rows: two groups ("Manual Saves" and "Autosaves"),
 * newest first in each. Empty slots are omitted. Damaged PARAM.SFO saves are
 * shown as Unreadable (cannot be loaded). Older autosaves come from
 * backups_root (when non-NULL and non-empty), including launcher backups. */
static int savedata_build_load_rows(const char* save_root, const char* backups_root,
                                    const char* prefix, uiov_save_row* rows,
                                    int max_rows, int* out_initial_sel)
{
    SvlEntry manuals[9];
    int n_man = 0;
    for (int slot = 1; slot <= 9; slot++) {
        char dir_name[32], label[32], slot_path[1024];
        snprintf(dir_name, sizeof(dir_name), "%s%d", prefix, slot);
        snprintf(label, sizeof(label), "Save %d", slot);
        if (savedata_join_path(slot_path, sizeof(slot_path), save_root, dir_name) != 0)
            continue;
        s64 mt = 0;
        int st = svl_inspect_slot(slot_path, dir_name, label, "", &manuals[n_man].row, &mt);
        if (st != 0) {
            manuals[n_man].mtime = mt;
            strncpy(manuals[n_man].sort_key, dir_name, sizeof(manuals[n_man].sort_key) - 1);
            n_man++;
        }
    }
    if (n_man > 1) qsort(manuals, (size_t)n_man, sizeof(manuals[0]), svl_cmp_desc);

    enum { MAX_AUTO = 96 };
    SvlEntry* autos = (SvlEntry*)calloc(MAX_AUTO, sizeof(SvlEntry));
    int n_auto = 0;
    if (autos) {
        char auto_dir[32], live_path[1024];
        snprintf(auto_dir, sizeof(auto_dir), "%s0", prefix);
        if (savedata_join_path(live_path, sizeof(live_path), save_root, auto_dir) == 0) {
            s64 mt = 0;
            int st = svl_inspect_slot(live_path, auto_dir, "Autosave", "", &autos[n_auto].row, &mt);
            if (st != 0) {
                autos[n_auto].mtime = mt;
                strncpy(autos[n_auto].sort_key, "9999-99-99 99-99-99", sizeof(autos[n_auto].sort_key) - 1);
                n_auto++;
            }
        }

        if (backups_root && backups_root[0]) {
#ifdef _WIN32
            char search[1024];
            if (savedata_join_path(search, sizeof(search), backups_root, "*") == 0) {
                WIN32_FIND_DATAA fd;
                HANDLE h = FindFirstFileA(search, &fd);
                if (h != INVALID_HANDLE_VALUE) {
                    do {
                        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
                        if (fd.cFileName[0] == '.') continue;
                        if (n_auto >= MAX_AUTO) break;
                        char bdir[1024], bslot[1024];
                        if (savedata_join_path(bdir, sizeof(bdir), backups_root, fd.cFileName) != 0 ||
                            savedata_join_path(bslot, sizeof(bslot), bdir, auto_dir) != 0)
                            continue;
                        s64 mt = 0;
                        int st = svl_inspect_slot(bslot, auto_dir, "Autosave", bslot,
                                                  &autos[n_auto].row, &mt);
                        if (st != 0) {
                            autos[n_auto].mtime = mt;
                            strncpy(autos[n_auto].sort_key, fd.cFileName,
                                    sizeof(autos[n_auto].sort_key) - 1);
                            n_auto++;
                        }
                    } while (FindNextFileA(h, &fd));
                    FindClose(h);
                }
            }
#else
            DIR* dp = opendir(backups_root);
            if (dp) {
                struct dirent* de;
                while ((de = readdir(dp)) != NULL && n_auto < MAX_AUTO) {
                    if (de->d_name[0] == '.') continue;
                    char bdir[1024], bslot[1024];
                    if (savedata_join_path(bdir, sizeof(bdir), backups_root, de->d_name) != 0 ||
                        savedata_join_path(bslot, sizeof(bslot), bdir, auto_dir) != 0)
                        continue;
                    s64 mt = 0;
                    int st = svl_inspect_slot(bslot, auto_dir, "Autosave", bslot,
                                              &autos[n_auto].row, &mt);
                    if (st != 0) {
                        autos[n_auto].mtime = mt;
                        strncpy(autos[n_auto].sort_key, de->d_name,
                                sizeof(autos[n_auto].sort_key) - 1);
                        n_auto++;
                    }
                }
                closedir(dp);
            }
#endif
        }
        if (n_auto > 1) qsort(autos, (size_t)n_auto, sizeof(autos[0]), svl_cmp_desc);
    }

    int count = 0;
    int init_sel = -1;

    if (n_man > 0 && count < max_rows) {
        svl_header(&rows[count++], "Manual Saves", n_man, 0);
        for (int i = 0; i < n_man && count < max_rows; i++) {
            rows[count] = manuals[i].row;
            if (init_sel < 0 && rows[count].kind == UIOV_SV_SAVE) init_sel = count;
            count++;
        }
    }

    if (n_auto > 0 && count < max_rows) {
        svl_header(&rows[count++], "Autosaves", n_auto, 0);
        for (int i = 0; i < n_auto && count < max_rows; i++) {
            rows[count] = autos[i].row;
            if (init_sel < 0 && rows[count].kind == UIOV_SV_SAVE) init_sel = count;
            count++;
        }
    }

    {   /* the newest save of both groups */
        s64 best = 0; int at = -1, k = 0, m = 0;
        for (int i = 0; i < count; i++) {
            if (rows[i].kind == UIOV_SV_HEADER) { k = 0; m++; continue; }
            const s64 t = m == 1 && n_man > 0 ? manuals[k].mtime : autos[k].mtime; k++;
            if (rows[i].kind == UIOV_SV_SAVE && t > best) { best = t; at = i; }
        }
        if (at >= 0) rows[at].newest = 1;
    }

    free(autos);
    if (init_sel < 0) {
        for (int i = 0; i < count; i++) {
            if (rows[i].kind != UIOV_SV_HEADER) { init_sel = i; break; }
        }
    }
    if (out_initial_sel) *out_initial_sel = init_sel < 0 ? 0 : init_sel;
    return count;
}

#endif /* PS3RECOMP_CELL_SAVEDATA_LIST_H */
