/*
 * ps3recomp - cellSaveData atomic file I/O and PARAM.SFO helpers
 *
 * Writes go to a temporary file in the same directory, are flushed to disk,
 * and replace the destination via MoveFileExA (Windows) or rename (POSIX).
 * Temporary files are hidden from save-file enumeration.
 */

#ifndef PS3RECOMP_CELL_SAVEDATA_IO_H
#define PS3RECOMP_CELL_SAVEDATA_IO_H

#include "cellSaveData.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
#  include <io.h>
#else
#  include <time.h>
#  include <unistd.h>
#endif

static int savedata_join_path(char* out, size_t n, const char* dir, const char* name)
{
    int r = snprintf(out, n, "%s/%s", dir, name);
    if (r < 0 || (size_t)r >= n) return -1;
#ifdef _WIN32
    for (char* p = out; *p; p++) {
        if (*p == '/') *p = '\\';
    }
#endif
    return 0;
}

static int savedata_temp_path(char* out, size_t n, const char* dir, const char* name)
{
    int r = snprintf(out, n, "%s/.%s.tmp", dir, name);
    if (r < 0 || (size_t)r >= n) return -1;
#ifdef _WIN32
    for (char* p = out; *p; p++) {
        if (*p == '/') *p = '\\';
    }
#endif
    return 0;
}

/* Temporary files written by savedata_atomic_write (.<name>.tmp) must never
 * appear in the guest's save file list. */
static int savedata_is_temp_file(const char* name)
{
    if (!name || name[0] != '.') return 0;
    size_t len = strlen(name);
    return len > 5 && strcmp(name + len - 4, ".tmp") == 0;
}

/* Replace dst_path with tmp_path. Retries for up to a second in case a virus
 * scanner is still holding the newly written file (same window as saves.rs). */
static int savedata_replace_file(const char* tmp_path, const char* dst_path)
{
#ifdef _WIN32
    const DWORD flags = MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH;
    if (MoveFileExA(tmp_path, dst_path, flags)) return 0;
    for (int i = 0; i < 10; i++) {
        Sleep(100);
        if (MoveFileExA(tmp_path, dst_path, flags)) return 0;
    }
    return -1;
#else
    if (rename(tmp_path, dst_path) == 0) return 0;
    for (int i = 0; i < 10; i++) {
        struct timespec ts;
        ts.tv_sec = 0;
        ts.tv_nsec = 100000000L;
        nanosleep(&ts, NULL);
        if (rename(tmp_path, dst_path) == 0) return 0;
    }
    return -1;
#endif
}

/* Flush stdio buffers and the OS file buffers to disk. */
static int savedata_flush_file(FILE* fp)
{
    if (fflush(fp) != 0) return -1;
#ifdef _WIN32
    int fd = _fileno(fp);
    if (fd < 0) return -1;
    HANDLE h = (HANDLE)_get_osfhandle(fd);
    if (h == INVALID_HANDLE_VALUE) return -1;
    if (!FlushFileBuffers(h)) return -1;
    return 0;
#else
    int fd = fileno(fp);
    if (fd < 0) return -1;
    return fsync(fd) == 0 ? 0 : -1;
#endif
}

/* Copy existing file into an open FILE* (at position 0). Returns 0 on success. */
static int savedata_copy_into(const char* src_path, FILE* dst_fp)
{
    FILE* src = fopen(src_path, "rb");
    if (!src) {
        return errno == ENOENT ? 0 : -1;
    }
    unsigned char buf[16384];
    for (;;) {
        size_t got = fread(buf, 1, sizeof(buf), src);
        if (got > 0) {
            if (fwrite(buf, 1, got, dst_fp) != got) {
                fclose(src);
                return -1;
            }
        }
        if (got < sizeof(buf)) {
            int err = ferror(src);
            fclose(src);
            return err ? -1 : 0;
        }
    }
}

/* Atomic write: write to tmp_path in the same directory, flush to disk, then
 * replace dst_path. When preserve_existing is non-zero (writes at an offset or
 * WRITE_NOTRUNC), the existing dst_path is copied into tmp_path first.
 * On any failure, dst_path is untouched, tmp_path is removed, and -1 is returned. */
static int savedata_atomic_write(const char* dst_path, const char* tmp_path,
                                 const void* data, size_t write_size,
                                 u64 offset, int preserve_existing)
{
    if (!dst_path || !tmp_path) return -1;
    if (write_size > 0 && !data) return -1;

    FILE* fp = fopen(tmp_path, preserve_existing ? "w+b" : "wb");
    if (!fp) return -1;

    if (preserve_existing) {
        if (savedata_copy_into(dst_path, fp) != 0) {
            fclose(fp);
            remove(tmp_path);
            return -1;
        }
    }

    if (preserve_existing || offset > 0) {
#ifdef _WIN32
        if (_fseeki64(fp, (long long)offset, SEEK_SET) != 0) {
#else
        if (fseeko(fp, (off_t)offset, SEEK_SET) != 0) {
#endif
            fclose(fp);
            remove(tmp_path);
            return -1;
        }
    }

    if (write_size > 0) {
        if (fwrite(data, 1, write_size, fp) != write_size) {
            fclose(fp);
            remove(tmp_path);
            return -1;
        }
    }

    if (savedata_flush_file(fp) != 0) {
        fclose(fp);
        remove(tmp_path);
        return -1;
    }

    if (fclose(fp) != 0) {
        remove(tmp_path);
        return -1;
    }

    if (savedata_replace_file(tmp_path, dst_path) != 0) {
        remove(tmp_path);
        return -1;
    }

    return 0;
}

/* Write a simplified text PARAM.SFO atomically. Returns 0 on success, -1 on error. */
static int savedata_write_param_sfo(const char* save_path, const CellSaveDataSystemFileParam* param)
{
    if (!save_path || !param) return -1;

    char sfo_path[1024];
    char tmp_path[1024];
    if (savedata_join_path(sfo_path, sizeof(sfo_path), save_path, "PARAM.SFO") != 0 ||
        savedata_temp_path(tmp_path, sizeof(tmp_path), save_path, "PARAM.SFO") != 0)
        return -1;

    char buf[2048];
    int n = snprintf(buf, sizeof(buf),
                     "TITLE=%.*s\n"
                     "SUB_TITLE=%.*s\n"
                     "DETAIL=%.*s\n"
                     "ATTRIBUTE=%u\n"
                     "LIST_PARAM=%.*s\n",
                     CELL_SAVEDATA_SYSP_TITLE_SIZE - 1, param->title,
                     CELL_SAVEDATA_SYSP_SUBTITLE_SIZE - 1, param->subTitle,
                     CELL_SAVEDATA_SYSP_DETAIL_SIZE - 1, param->detail,
                     param->attribute,
                     CELL_SAVEDATA_SYSP_LPARAM_SIZE - 1, param->listParam);
    if (n < 0 || (size_t)n >= sizeof(buf)) return -1;

    return savedata_atomic_write(sfo_path, tmp_path, buf, (size_t)n, 0, 0);
}

/* Read simplified text PARAM.SFO. DETAIL may span multiple lines up to the next
 * known key; lines containing '=' that do not start with one of the five known
 * key names stay part of DETAIL. */
static void savedata_read_param_sfo(const char* save_path, CellSaveDataSystemFileParam* param)
{
    if (!param) return;
    memset(param, 0, sizeof(CellSaveDataSystemFileParam));
    if (!save_path) return;

    char sfo_path[1024];
    if (savedata_join_path(sfo_path, sizeof(sfo_path), save_path, "PARAM.SFO") != 0)
        return;

    FILE* fp = fopen(sfo_path, "rb");
    if (!fp) return;

    char line[2048];
    int in_detail = 0;
    size_t detail_len = 0;
    const size_t detail_cap = CELL_SAVEDATA_SYSP_DETAIL_SIZE - 1;

    while (fgets(line, sizeof(line), fp)) {
        size_t len = strlen(line);
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r'))
            line[--len] = '\0';

        if (strncmp(line, "TITLE=", 6) == 0) {
            in_detail = 0;
            strncpy(param->title, line + 6, CELL_SAVEDATA_SYSP_TITLE_SIZE - 1);
            param->title[CELL_SAVEDATA_SYSP_TITLE_SIZE - 1] = '\0';
        } else if (strncmp(line, "SUB_TITLE=", 10) == 0) {
            in_detail = 0;
            strncpy(param->subTitle, line + 10, CELL_SAVEDATA_SYSP_SUBTITLE_SIZE - 1);
            param->subTitle[CELL_SAVEDATA_SYSP_SUBTITLE_SIZE - 1] = '\0';
        } else if (strncmp(line, "DETAIL=", 7) == 0) {
            in_detail = 1;
            const char* val = line + 7;
            size_t vlen = strlen(val);
            if (vlen > detail_cap) vlen = detail_cap;
            memcpy(param->detail, val, vlen);
            detail_len = vlen;
            param->detail[detail_len] = '\0';
        } else if (strncmp(line, "ATTRIBUTE=", 10) == 0) {
            in_detail = 0;
            param->attribute = (u32)strtoul(line + 10, NULL, 10);
        } else if (strncmp(line, "LIST_PARAM=", 11) == 0) {
            in_detail = 0;
            strncpy(param->listParam, line + 11, CELL_SAVEDATA_SYSP_LPARAM_SIZE - 1);
            param->listParam[CELL_SAVEDATA_SYSP_LPARAM_SIZE - 1] = '\0';
        } else if (in_detail) {
            if (detail_len < detail_cap) {
                param->detail[detail_len++] = '\n';
                size_t avail = detail_cap - detail_len;
                size_t copy = len < avail ? len : avail;
                if (copy > 0) {
                    memcpy(param->detail + detail_len, line, copy);
                    detail_len += copy;
                }
                param->detail[detail_len] = '\0';
            }
        }
    }
    fclose(fp);
}

#endif /* PS3RECOMP_CELL_SAVEDATA_IO_H */
