/*
 * ps3recomp - cellSaveData older-autosave archival (step 3)
 *
 * Before the game overwrites <prefix>0, copies the previous autosave into
 * gamedata/save-backups/<YYYY-MM-DD HH-MM-SS> (automatic)/ with a
 * made-by-game.txt marker, deduplicating against the newest kept STATE and
 * pruning only game-created backups above the configured limit.
 */

#ifndef PS3RECOMP_CELL_SAVEDATA_BACKUPS_H
#define PS3RECOMP_CELL_SAVEDATA_BACKUPS_H

#include "cellSaveData_io.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#ifdef _WIN32
#  include <direct.h>
#  include <windows.h>
#  define SDB_MKDIR(p) _mkdir(p)
#  define SDB_STAT     _stat64
#  define SDB_STAT_T   struct __stat64
#else
#  include <dirent.h>
#  include <sys/types.h>
#  include <unistd.h>
#  define SDB_MKDIR(p) mkdir(p, 0755)
#  define SDB_STAT     stat
#  define SDB_STAT_T   struct stat
#endif

/* Active autosave limit: -1 = not set by menu (use AUTOSAVES env, default 10). */
static volatile int g_ui_autosaves_default = -1;

static void sdb_ensure_dirs(const char* path)
{
    char tmp[1024];
    strncpy(tmp, path, sizeof(tmp) - 1);
    tmp[sizeof(tmp) - 1] = '\0';
    for (char* p = tmp + 1; *p; p++) {
        if (*p == '/' || *p == '\\') {
            char saved = *p;
            *p = '\0';
            SDB_MKDIR(tmp);
            *p = saved;
        }
    }
    SDB_MKDIR(tmp);
}

static int sdb_path_exists(const char* path)
{
    SDB_STAT_T st;
    return SDB_STAT(path, &st) == 0;
}

static int sdb_is_autosave_slot(const char* dirName)
{
    if (!dirName) return 0;
    size_t len = strlen(dirName);
    return len >= 11 && strcmp(dirName + len - 11, "_INFAMOUS_0") == 0;
}

/* Parse trailing " N" suffix on a backup folder name (no suffix = 1). */
static int sdb_name_suffix(const char* name)
{
    const char* sp = strrchr(name, ' ');
    if (!sp || !sp[1]) return 1;
    for (const char* p = sp + 1; *p; p++) {
        if (!isdigit((unsigned char)*p)) return 1;
    }
    int v = atoi(sp + 1);
    return v > 0 ? v : 1;
}

/* Compare backup folder names descending (newest first). */
static int sdb_compare_names_desc(const char* a, const char* b)
{
    int cmp19 = strncmp(b, a, 19);
    if (cmp19 != 0) return cmp19;
    int sa = sdb_name_suffix(a);
    int sb = sdb_name_suffix(b);
    if (sa != sb) return (sb > sa) - (sb < sa);
    return strcmp(b, a);
}

static int sdb_qsort_names_desc(const void* pa, const void* pb)
{
    const char* a = (const char*)pa;
    const char* b = (const char*)pb;
    return sdb_compare_names_desc(a, b);
}

/* Return 1 if two regular files have identical contents, 0 otherwise. */
static int sdb_files_equal(const char* path_a, const char* path_b)
{
    FILE* fa = fopen(path_a, "rb");
    if (!fa) return 0;
    FILE* fb = fopen(path_b, "rb");
    if (!fb) { fclose(fa); return 0; }

    unsigned char ba[8192], bb[8192];
    int equal = 1;
    for (;;) {
        size_t na = fread(ba, 1, sizeof(ba), fa);
        size_t nb = fread(bb, 1, sizeof(bb), fb);
        if (na != nb || (na > 0 && memcmp(ba, bb, na) != 0)) {
            equal = 0;
            break;
        }
        if (na < sizeof(ba)) {
            if (ferror(fa) || ferror(fb)) equal = 0;
            break;
        }
    }
    fclose(fa);
    fclose(fb);
    return equal;
}

static int sdb_copy_file(const char* src, const char* dst)
{
    FILE* in = fopen(src, "rb");
    if (!in) return -1;
    FILE* out = fopen(dst, "wb");
    if (!out) { fclose(in); return -1; }

    unsigned char buf[16384];
    int ok = 1;
    for (;;) {
        size_t got = fread(buf, 1, sizeof(buf), in);
        if (got > 0 && fwrite(buf, 1, got, out) != got) {
            ok = 0;
            break;
        }
        if (got < sizeof(buf)) {
            if (ferror(in)) ok = 0;
            break;
        }
    }
    fclose(in);
    if (ok && savedata_flush_file(out) != 0) ok = 0;
    if (fclose(out) != 0) ok = 0;
    if (!ok) {
        remove(dst);
        return -1;
    }

#ifdef _WIN32
    /* Preserve the source file's timestamps so PARAM.SFO / STATE keep their age. */
    {
        HANDLE hs = CreateFileA(src, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        if (hs != INVALID_HANDLE_VALUE) {
            FILETIME ft_c, ft_a, ft_w;
            if (GetFileTime(hs, &ft_c, &ft_a, &ft_w)) {
                HANDLE hd = CreateFileA(dst, FILE_WRITE_ATTRIBUTES,
                                        FILE_SHARE_READ | FILE_SHARE_WRITE,
                                        NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
                if (hd != INVALID_HANDLE_VALUE) {
                    SetFileTime(hd, &ft_c, &ft_a, &ft_w);
                    CloseHandle(hd);
                }
            }
            CloseHandle(hs);
        }
    }
#endif
    return 0;
}

static int sdb_copy_save_dir(const char* src_dir, const char* dst_dir)
{
    sdb_ensure_dirs(dst_dir);
#ifdef _WIN32
    char search[1024];
    if (savedata_join_path(search, sizeof(search), src_dir, "*") != 0) return -1;
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(search, &fd);
    if (h == INVALID_HANDLE_VALUE) return -1;
    int ok = 1;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        if (savedata_is_temp_file(fd.cFileName)) continue;
        char sp[1024], dp[1024];
        if (savedata_join_path(sp, sizeof(sp), src_dir, fd.cFileName) != 0 ||
            savedata_join_path(dp, sizeof(dp), dst_dir, fd.cFileName) != 0 ||
            sdb_copy_file(sp, dp) != 0) {
            ok = 0;
            break;
        }
    } while (FindNextFileA(h, &fd));
    FindClose(h);
    return ok ? 0 : -1;
#else
    DIR* dp = opendir(src_dir);
    if (!dp) return -1;
    struct dirent* de;
    int ok = 1;
    while ((de = readdir(dp)) != NULL) {
        if (de->d_name[0] == '.' && (!de->d_name[1] || (de->d_name[1] == '.' && !de->d_name[2])))
            continue;
        if (savedata_is_temp_file(de->d_name)) continue;
        char sp[1024], dp_path[1024];
        if (savedata_join_path(sp, sizeof(sp), src_dir, de->d_name) != 0 ||
            savedata_join_path(dp_path, sizeof(dp_path), dst_dir, de->d_name) != 0) {
            ok = 0;
            break;
        }
        SDB_STAT_T st;
        if (SDB_STAT(sp, &st) != 0 || S_ISDIR(st.st_mode)) continue;
        if (sdb_copy_file(sp, dp_path) != 0) {
            ok = 0;
            break;
        }
    }
    closedir(dp);
    return ok ? 0 : -1;
#endif
}

/* Safely remove a backup directory tree (never follows symlinks / reparse points). */
static void sdb_remove_tree(const char* path)
{
#ifdef _WIN32
    DWORD attr = GetFileAttributesA(path);
    if (attr == INVALID_FILE_ATTRIBUTES) return;
    if (attr & FILE_ATTRIBUTE_REPARSE_POINT) return;
    if (!(attr & FILE_ATTRIBUTE_DIRECTORY)) {
        DeleteFileA(path);
        return;
    }
    char search[1024];
    if (savedata_join_path(search, sizeof(search), path, "*") != 0) return;
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(search, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (!strcmp(fd.cFileName, ".") || !strcmp(fd.cFileName, "..")) continue;
            char child[1024];
            if (savedata_join_path(child, sizeof(child), path, fd.cFileName) == 0) {
                if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) continue;
                if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
                    sdb_remove_tree(child);
                else
                    DeleteFileA(child);
            }
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    RemoveDirectoryA(path);
#else
    SDB_STAT_T st;
    if (lstat(path, &st) != 0 || S_ISLNK(st.st_mode)) return;
    if (!S_ISDIR(st.st_mode)) { unlink(path); return; }
    DIR* dp = opendir(path);
    if (dp) {
        struct dirent* de;
        while ((de = readdir(dp)) != NULL) {
            if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
            char child[1024];
            if (savedata_join_path(child, sizeof(child), path, de->d_name) == 0)
                sdb_remove_tree(child);
        }
        closedir(dp);
    }
    rmdir(path);
#endif
}

static int sdb_rename_dir(const char* src_dir, const char* dst_dir)
{
#ifdef _WIN32
    if (MoveFileExA(src_dir, dst_dir, MOVEFILE_WRITE_THROUGH)) return 0;
    for (int i = 0; i < 10; i++) {
        Sleep(100);
        if (MoveFileExA(src_dir, dst_dir, MOVEFILE_WRITE_THROUGH)) return 0;
    }
    return -1;
#else
    if (rename(src_dir, dst_dir) == 0) return 0;
    for (int i = 0; i < 10; i++) {
        struct timespec ts;
        ts.tv_sec = 0;
        ts.tv_nsec = 100000000L;
        nanosleep(&ts, NULL);
        if (rename(src_dir, dst_dir) == 0) return 0;
    }
    return -1;
#endif
}

/* Format mtime (seconds since epoch) as local "YYYY-MM-DD HH-MM-SS (automatic)". */
static void sdb_format_backup_name(time_t t, char* out, size_t n)
{
    struct tm lt;
    memset(&lt, 0, sizeof(lt));
#ifdef _WIN32
    if (localtime_s(&lt, &t) != 0) {
        time_t now = time(NULL);
        localtime_s(&lt, &now);
    }
#else
    if (!localtime_r(&t, &lt)) {
        time_t now = time(NULL);
        localtime_r(&now, &lt);
    }
#endif
    snprintf(out, n, "%04d-%02d-%02d %02d-%02d-%02d (automatic)",
             lt.tm_year + 1900, lt.tm_mon + 1, lt.tm_mday,
             lt.tm_hour, lt.tm_min, lt.tm_sec);
}

/* Find the newest backup folder in backups_root that holds dirName/STATE. */
static int sdb_find_newest_kept_state(const char* backups_root, const char* dirName,
                                      char* out_state_path, size_t out_n)
{
    char best_name[256] = { 0 };
#ifdef _WIN32
    char search[1024];
    if (savedata_join_path(search, sizeof(search), backups_root, "*") != 0) return 0;
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(search, &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
        if (fd.cFileName[0] == '.') continue;
        char bdir[1024], sdir[1024], stp[1024];
        if (savedata_join_path(bdir, sizeof(bdir), backups_root, fd.cFileName) != 0 ||
            savedata_join_path(sdir, sizeof(sdir), bdir, dirName) != 0 ||
            savedata_join_path(stp, sizeof(stp), sdir, "STATE") != 0)
            continue;
        if (!sdb_path_exists(stp)) continue;
        if (!best_name[0] || sdb_compare_names_desc(fd.cFileName, best_name) < 0) {
            strncpy(best_name, fd.cFileName, sizeof(best_name) - 1);
            best_name[sizeof(best_name) - 1] = '\0';
        }
    } while (FindNextFileA(h, &fd));
    FindClose(h);
#else
    DIR* dp = opendir(backups_root);
    if (!dp) return 0;
    struct dirent* de;
    while ((de = readdir(dp)) != NULL) {
        if (de->d_name[0] == '.') continue;
        char bdir[1024], sdir[1024], stp[1024];
        if (savedata_join_path(bdir, sizeof(bdir), backups_root, de->d_name) != 0 ||
            savedata_join_path(sdir, sizeof(sdir), bdir, dirName) != 0 ||
            savedata_join_path(stp, sizeof(stp), sdir, "STATE") != 0)
            continue;
        if (!sdb_path_exists(stp)) continue;
        if (!best_name[0] || sdb_compare_names_desc(de->d_name, best_name) < 0) {
            strncpy(best_name, de->d_name, sizeof(best_name) - 1);
            best_name[sizeof(best_name) - 1] = '\0';
        }
    }
    closedir(dp);
#endif
    if (!best_name[0]) return 0;
    char bdir[1024], sdir[1024];
    if (savedata_join_path(bdir, sizeof(bdir), backups_root, best_name) != 0 ||
        savedata_join_path(sdir, sizeof(sdir), bdir, dirName) != 0 ||
        savedata_join_path(out_state_path, out_n, sdir, "STATE") != 0)
        return 0;
    return 1;
}

/* Prune oldest game-created backups (only folders containing made-by-game.txt). */
static void sdb_prune_game_backups(const char* backups_root, int limit)
{
    if (limit < 0) return;
    enum { MAX_BACKUPS = 512 };
    char (*names)[256] = (char (*)[256])calloc(MAX_BACKUPS, 256);
    if (!names) return;
    int count = 0;

#ifdef _WIN32
    char search[1024];
    if (savedata_join_path(search, sizeof(search), backups_root, "*") == 0) {
        WIN32_FIND_DATAA fd;
        HANDLE h = FindFirstFileA(search, &fd);
        if (h != INVALID_HANDLE_VALUE) {
            do {
                if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
                if (fd.cFileName[0] == '.') continue;
                char bdir[1024], marker[1024];
                if (savedata_join_path(bdir, sizeof(bdir), backups_root, fd.cFileName) != 0 ||
                    savedata_join_path(marker, sizeof(marker), bdir, "made-by-game.txt") != 0)
                    continue;
                if (!sdb_path_exists(marker)) continue;
                if (count < MAX_BACKUPS) {
                    strncpy(names[count], fd.cFileName, 255);
                    names[count][255] = '\0';
                    count++;
                }
            } while (FindNextFileA(h, &fd));
            FindClose(h);
        }
    }
#else
    DIR* dp = opendir(backups_root);
    if (dp) {
        struct dirent* de;
        while ((de = readdir(dp)) != NULL) {
            if (de->d_name[0] == '.') continue;
            char bdir[1024], marker[1024];
            if (savedata_join_path(bdir, sizeof(bdir), backups_root, de->d_name) != 0 ||
                savedata_join_path(marker, sizeof(marker), bdir, "made-by-game.txt") != 0)
                continue;
            if (!sdb_path_exists(marker)) continue;
            if (count < MAX_BACKUPS) {
                strncpy(names[count], de->d_name, 255);
                names[count][255] = '\0';
                count++;
            }
        }
        closedir(dp);
    }
#endif

    if (count > limit) {
        qsort(names, (size_t)count, 256, sdb_qsort_names_desc);
        for (int i = limit; i < count; i++) {
            char bdir[1024];
            if (savedata_join_path(bdir, sizeof(bdir), backups_root, names[i]) == 0)
                sdb_remove_tree(bdir);
        }
    }
    free(names);
}

/* Copy the existing autosave at save_path into backups_root before it is
 * overwritten. Never stops the save: on failure prints one line and returns -1.
 * Returns 0 on success or skip (limit <= 0, incomplete, or duplicate STATE). */
static int savedata_archive_autosave(const char* save_path, const char* dirName,
                                     const char* backups_root, int limit)
{
    if (!save_path || !dirName || !backups_root || limit <= 0) return 0;

    char sfo_path[1024], state_path[1024];
    if (savedata_join_path(sfo_path, sizeof(sfo_path), save_path, "PARAM.SFO") != 0 ||
        savedata_join_path(state_path, sizeof(state_path), save_path, "STATE") != 0)
        return 0;

    SDB_STAT_T sfo_st, state_st;
    if (SDB_STAT(sfo_path, &sfo_st) != 0 || SDB_STAT(state_path, &state_st) != 0 ||
        state_st.st_size <= 0)
        return 0;

    /* Skip if identical to the newest kept autosave's STATE. */
    char newest_state[1024];
    if (sdb_find_newest_kept_state(backups_root, dirName, newest_state, sizeof(newest_state)) &&
        sdb_files_equal(state_path, newest_state))
        return 0;

    sdb_ensure_dirs(backups_root);

    char base_name[128], final_name[160], dst_dir[1024];
    sdb_format_backup_name((time_t)sfo_st.st_mtime, base_name, sizeof(base_name));
    strncpy(final_name, base_name, sizeof(final_name) - 1);
    final_name[sizeof(final_name) - 1] = '\0';

    int suffix = 2;
    for (;;) {
        if (savedata_join_path(dst_dir, sizeof(dst_dir), backups_root, final_name) != 0) {
            printf("[cellSaveData] autosave backup failed: backup path too long\n");
            return -1;
        }
        if (!sdb_path_exists(dst_dir)) break;
        snprintf(final_name, sizeof(final_name), "%s %d", base_name, suffix++);
    }

    char tmp_dir[1024], tmp_slot[1024], marker[1024];
    if (savedata_join_path(tmp_dir, sizeof(tmp_dir), backups_root, ".unfinished-game") != 0 ||
        savedata_join_path(tmp_slot, sizeof(tmp_slot), tmp_dir, dirName) != 0 ||
        savedata_join_path(marker, sizeof(marker), tmp_dir, "made-by-game.txt") != 0) {
        printf("[cellSaveData] autosave backup failed: temporary path too long\n");
        return -1;
    }

    sdb_remove_tree(tmp_dir);
    if (sdb_copy_save_dir(save_path, tmp_slot) != 0) {
        sdb_remove_tree(tmp_dir);
        printf("[cellSaveData] autosave backup failed: could not copy '%s'\n", save_path);
        return -1;
    }

    FILE* mf = fopen(marker, "wb");
    if (!mf || fclose(mf) != 0) {
        if (mf) fclose(mf);
        sdb_remove_tree(tmp_dir);
        printf("[cellSaveData] autosave backup failed: could not create made-by-game.txt\n");
        return -1;
    }

    if (sdb_rename_dir(tmp_dir, dst_dir) != 0) {
        sdb_remove_tree(tmp_dir);
        printf("[cellSaveData] autosave backup failed: could not rename to '%s'\n", final_name);
        return -1;
    }

    sdb_prune_game_backups(backups_root, limit);
    return 0;
}

#endif /* PS3RECOMP_CELL_SAVEDATA_BACKUPS_H */
