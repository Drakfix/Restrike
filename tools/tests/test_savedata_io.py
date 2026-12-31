"""Tests for cellSaveData atomic I/O, PARAM.SFO parsing, and crash-safe save/Continue."""

import os
import subprocess
import tempfile
import unittest

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
VS_DEV_CMD = r"C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7\Tools\VsDevCmd.bat"


def compile_and_run_c(testcase, c_source, extra_includes, args, env=None):
    inc_sys = os.path.join(ROOT, "ps3recomp", "libs", "system")
    inc_emu = os.path.join(ROOT, "ps3recomp", "include")
    includes = [inc_sys, inc_emu] + list(extra_includes)

    if os.name == "nt" and not os.path.isfile(VS_DEV_CMD):
        testcase.skipTest("Visual Studio 2022 Build Tools (VsDevCmd.bat) not found")

    with tempfile.TemporaryDirectory(prefix="restrike-savedata-test-") as td:
        src = os.path.join(td, "test_prog.c")
        exe = os.path.join(td, "test_prog.exe" if os.name == "nt" else "test_prog")
        work = os.path.join(td, "work")
        os.makedirs(work)
        with open(src, "w", encoding="utf-8") as f:
            f.write(c_source)

        if os.name == "nt":
            inc_flags = " ".join(f'/I"{p}"' for p in includes)
            bat = os.path.join(td, "build.cmd")
            with open(bat, "w", encoding="utf-8") as bf:
                bf.write(
                    "@echo off\n"
                    f'call "{VS_DEV_CMD}" -arch=x64 -host_arch=x64 >nul 2>&1\n'
                    "if errorlevel 1 exit /b 1\n"
                    f'clang-cl /nologo /W3 /D_CRT_SECURE_NO_WARNINGS {inc_flags} "{src}" /Fe:"{exe}" user32.lib\n'
                )
            comp = subprocess.run(["cmd", "/c", bat], cwd=td, capture_output=True, text=True)
        else:
            inc_flags = [f"-I{p}" for p in includes]
            comp = subprocess.run(
                ["cc", "-Wall", "-Wextra", *inc_flags, src, "-o", exe, "-lm"],
                cwd=td, capture_output=True, text=True,
            )
        testcase.assertEqual(comp.returncode, 0, msg=f"Compile failed:\n{comp.stdout}\n{comp.stderr}")

        run_env = os.environ.copy()
        if env:
            for k, v in env.items():
                run_env[k] = v.replace("{WORK}", work)
        run_args = [a.replace("{WORK}", work) for a in args]
        run = subprocess.run([exe, *run_args], cwd=td, env=run_env, capture_output=True, text=True)
        testcase.assertEqual(run.returncode, 0, msg=f"Test binary failed:\n{run.stdout}\n{run.stderr}")
        return run.stdout


C_IO_HARNESS = r'''
#include "cellSaveData_io.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int read_all(const char* path, unsigned char* buf, size_t cap, size_t* out_len)
{
    FILE* fp = fopen(path, "rb");
    if (!fp) return -1;
    size_t n = fread(buf, 1, cap, fp);
    int err = ferror(fp);
    fclose(fp);
    if (err) return -1;
    *out_len = n;
    return 0;
}

static int file_exists(const char* path)
{
    FILE* fp = fopen(path, "rb");
    if (!fp) return 0;
    fclose(fp);
    return 1;
}

static void check_bytes(const char* path, const void* expected, size_t expected_len)
{
    unsigned char buf[4096];
    size_t got = 0;
    assert(read_all(path, buf, sizeof(buf), &got) == 0);
    assert(got == expected_len);
    if (expected_len > 0) {
        assert(memcmp(buf, expected, expected_len) == 0);
    }
}

int main(int argc, char** argv)
{
    assert(argc == 2);
    const char* dir = argv[1];
    char dst[1024];
    char tmp[1024];

    /* 1. Normal write: create and overwrite (truncating shorter) */
    assert(savedata_join_path(dst, sizeof(dst), dir, "STATE") == 0);
    assert(savedata_temp_path(tmp, sizeof(tmp), dir, "STATE") == 0);
    const char* initial = "0123456789ABCDEF";
    assert(savedata_atomic_write(dst, tmp, initial, 16, 0, 0) == 0);
    assert(!file_exists(tmp));
    check_bytes(dst, initial, 16);

    const char* shorter = "SHORT";
    assert(savedata_atomic_write(dst, tmp, shorter, 5, 0, 0) == 0);
    assert(!file_exists(tmp));
    check_bytes(dst, shorter, 5);

    /* 2. Write at an offset (preserves bytes before and after) */
    assert(savedata_atomic_write(dst, tmp, "0123456789", 10, 0, 0) == 0);
    assert(savedata_atomic_write(dst, tmp, "XYZ", 3, 4, 1) == 0);
    assert(!file_exists(tmp));
    check_bytes(dst, "0123XYZ789", 10);

    /* 3. Write without shortening (offset 0, preserve_existing = 1) */
    assert(savedata_atomic_write(dst, tmp, "AB", 2, 0, 1) == 0);
    assert(!file_exists(tmp));
    check_bytes(dst, "AB23XYZ789", 10);

    /* 4. Size 0 with NULL buffer (e.g. ICON0.PNG) */
    char icon[1024], icon_tmp[1024];
    assert(savedata_join_path(icon, sizeof(icon), dir, "ICON0.PNG") == 0);
    assert(savedata_temp_path(icon_tmp, sizeof(icon_tmp), dir, "ICON0.PNG") == 0);
    assert(savedata_atomic_write(icon, icon_tmp, NULL, 0, 0, 0) == 0);
    assert(!file_exists(icon_tmp));
    check_bytes(icon, "", 0);

    /* 5. Failed last step: old file stays unchanged byte-for-byte */
#ifdef _WIN32
    {
        const unsigned char orig[] = { 0xDE, 0xAD, 0xBE, 0xEF, 0x01, 0x02, 0x03, 0x04 };
        assert(savedata_atomic_write(dst, tmp, orig, sizeof(orig), 0, 0) == 0);

        /* Hold dst open without FILE_SHARE_DELETE so MoveFileExA fails. */
        HANDLE lock = CreateFileA(dst, GENERIC_READ, FILE_SHARE_READ, NULL,
                                  OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        assert(lock != INVALID_HANDLE_VALUE);

        const unsigned char replacement[] = { 0xFF, 0xFF, 0xFF, 0xFF };
        int rc = savedata_atomic_write(dst, tmp, replacement, sizeof(replacement), 0, 0);
        CloseHandle(lock);

        assert(rc != 0);
        assert(!file_exists(tmp));
        check_bytes(dst, orig, sizeof(orig));
    }
#endif

    /* 6. Temp file filter: only our own .<name>.tmp pattern */
    assert(savedata_is_temp_file(".STATE.tmp") == 1);
    assert(savedata_is_temp_file(".PARAM.SFO.tmp") == 1);
    assert(savedata_is_temp_file(".a.tmp") == 1);
    assert(savedata_is_temp_file("..tmp") == 0);
    assert(savedata_is_temp_file(".hidden") == 0);
    assert(savedata_is_temp_file("STATE.tmp") == 0);
    assert(savedata_is_temp_file("STATE") == 0);
    assert(savedata_is_temp_file("ICON0.PNG") == 0);

    /* 7. PARAM.SFO: 7-line DETAIL, lines containing '=', and old single-line files */
    {
        CellSaveDataSystemFileParam w, r;
        memset(&w, 0, sizeof(w));
        strncpy(w.title, "inFamous", sizeof(w.title) - 1);
        strncpy(w.subTitle, "12. The Rescue", sizeof(w.subTitle) - 1);
        const char* seven_lines =
            "Reputation: Champion\n"
            "Completion: 13%\n"
            "Powers and Upgrades: 21\n"
            "Districts: 4 of 84\n"
            "Dead Drops: 3 of 32\n"
            "Blast Shards: 15 of 350\n"
            "Stunts: 8 of 21";
        strncpy(w.detail, seven_lines, sizeof(w.detail) - 1);
        w.attribute = 42;
        strncpy(w.listParam, "LP01", sizeof(w.listParam) - 1);

        assert(savedata_write_param_sfo(dir, &w) == 0);
        savedata_read_param_sfo(dir, &r);
        assert(strcmp(r.title, w.title) == 0);
        assert(strcmp(r.subTitle, w.subTitle) == 0);
        assert(strcmp(r.detail, seven_lines) == 0);
        assert(r.attribute == 42);
        assert(strcmp(r.listParam, "LP01") == 0);
    }

    {
        CellSaveDataSystemFileParam w, r;
        memset(&w, 0, sizeof(w));
        strncpy(w.title, "inFamous", sizeof(w.title) - 1);
        strncpy(w.subTitle, "(Autosave) 14. Return to Zeke's Roof", sizeof(w.subTitle) - 1);
        const char* with_eq = "Line 1\nNOT_A_KEY=123\nA = B\nLine 4";
        strncpy(w.detail, with_eq, sizeof(w.detail) - 1);
        w.attribute = 1;
        assert(savedata_write_param_sfo(dir, &w) == 0);
        savedata_read_param_sfo(dir, &r);
        assert(strcmp(r.detail, with_eq) == 0);
        assert(r.attribute == 1);
    }

    /* Old single-line PARAM.SFO with CRLF endings */
    {
        char sfo[1024];
        assert(savedata_join_path(sfo, sizeof(sfo), dir, "PARAM.SFO") == 0);
        FILE* fp = fopen(sfo, "wb");
        assert(fp != NULL);
        fputs("TITLE=OldTitle\r\nSUB_TITLE=OldSub\r\nDETAIL=SingleLine\r\nATTRIBUTE=7\r\nLIST_PARAM=OLD\r\n", fp);
        fclose(fp);

        CellSaveDataSystemFileParam r;
        savedata_read_param_sfo(dir, &r);
        assert(strcmp(r.title, "OldTitle") == 0);
        assert(strcmp(r.subTitle, "OldSub") == 0);
        assert(strcmp(r.detail, "SingleLine") == 0);
        assert(r.attribute == 7);
        assert(strcmp(r.listParam, "OLD") == 0);
    }

    printf("ALL SAVEDATA IO TESTS OK\n");
    return 0;
}
'''


C_CELLSAVEDATA_HARNESS = r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ps3emu/guest_call.h"
#include "cellSaveData.h"

/* Minimal runtime shims so cellSaveData.c can be included and tested directly. */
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
{
    (void)nid; (void)name; (void)fn;
}
int uiov_dialog_available(void) { return 0; }
void uiov_dialog_open(const char* msg, int kind, int default_no) { (void)msg; (void)kind; (void)default_no; }
int uiov_dialog_result(void) { return 0; }
void uiov_dialog_close(void) {}
unsigned long long uiov_last_draw_ms(void) { return 0; }
int uiov_is_closing(void) { return 0; }
struct uiov_save_row;
void uiov_saves_open(int is_save, const struct uiov_save_row* rows, int count, int initial_sel)
{ (void)is_save; (void)rows; (void)count; (void)initial_sel; }
int uiov_saves_result(int* out_index) { if (out_index) *out_index = -1; return -1; }
void uiov_saves_close(void) {}

#include "cellSaveData.c"

/* Guest memory layout inside our 2 MB test vm_base */
#define EA_SCRATCH     0x00100000u
#define EA_SETLIST     0x00010000u
#define EA_SETBUF      0x00010100u
#define EA_DIRBUF      0x00011000u
#define EA_PREFIX      0x00012000u
#define EA_DIRNAME     0x00012100u
#define EA_FILENAME    0x00012200u
#define EA_FILEBUF     0x00013000u
#define EA_SETPARAM    0x00015000u
#define EA_FIXED_DIR   0x00016000u

#define OPD_SAVE_STAT  0x00001001u
#define OPD_SAVE_FILE  0x00001002u
#define OPD_LOAD_FIXED 0x00002001u
#define OPD_LOAD_STAT  0x00002002u
#define OPD_LOAD_FILE  0x00002003u

static const char* g_save_subtitle = "1. First";
static const char* g_save_payload = "PAYLOAD_V1";
static int g_save_file_step = 0;

static char g_loaded_dir[64];
static char g_loaded_subtitle[128];
static char g_loaded_payload[256];
static u32  g_loaded_size = 0;
static int  g_load_file_step = 0;

static void test_guest_caller(uint32_t opd,
                              uint64_t r3, uint64_t r4, uint64_t r5,
                              uint64_t r6, uint64_t r7, uint64_t r8,
                              uint64_t r9, uint64_t r10)
{
    (void)r6; (void)r7; (void)r8; (void)r9; (void)r10;
    uint32_t cb_ea = (uint32_t)r3;
    uint32_t get_ea = (uint32_t)r4;
    uint32_t set_ea = (uint32_t)r5;

    if (opd == OPD_SAVE_STAT) {
        g_save_file_step = 0;
        memset(vm_base + EA_SETPARAM, 0, sizeof(CellSaveDataSystemFileParam));
        CellSaveDataSystemFileParam* sp = (CellSaveDataSystemFileParam*)(vm_base + EA_SETPARAM);
        strncpy(sp->title, "inFamous", sizeof(sp->title) - 1);
        strncpy(sp->subTitle, g_save_subtitle, sizeof(sp->subTitle) - 1);
        strncpy(sp->detail, "Reputation: Hero\nCompletion: 10%", sizeof(sp->detail) - 1);
        sp->attribute = 0;
        vm_write32(set_ea + 0, EA_SETPARAM);
        vm_write32(cb_ea + 0, CELL_SAVEDATA_CBRESULT_OK_NEXT);
        return;
    }

    if (opd == OPD_SAVE_FILE) {
        if (g_save_file_step == 0) {
            /* Step 0: empty ICON0.PNG (NULL buf, size 0) like inFamous */
            vm_write32(set_ea + 0, CELL_SAVEDATA_FILEOP_WRITE);
            vm_write32(set_ea + 8, CELL_SAVEDATA_FILETYPE_CONTENT_ICON0);
            vm_write32(set_ea + 28, 0);
            vm_write32(set_ea + 32, 0);
            vm_write32(set_ea + 36, 0);
            vm_write32(set_ea + 40, 0);
            vm_write32(set_ea + 44, 0);
            vm_write32(cb_ea + 0, CELL_SAVEDATA_CBRESULT_OK_NEXT);
            g_save_file_step = 1;
        } else if (g_save_file_step == 1) {
            /* Step 1: write STATE */
            u32 len = (u32)strlen(g_save_payload);
            strcpy((char*)(vm_base + EA_FILENAME), "STATE");
            memcpy(vm_base + EA_FILEBUF, g_save_payload, len);
            vm_write32(set_ea + 0, CELL_SAVEDATA_FILEOP_WRITE);
            vm_write32(set_ea + 8, CELL_SAVEDATA_FILETYPE_NORMALFILE);
            vm_write32(set_ea + 28, EA_FILENAME);
            vm_write32(set_ea + 32, 0);
            vm_write32(set_ea + 36, len);
            vm_write32(set_ea + 40, len);
            vm_write32(set_ea + 44, EA_FILEBUF);
            vm_write32(cb_ea + 0, CELL_SAVEDATA_CBRESULT_OK_NEXT);
            g_save_file_step = 2;
        } else {
            vm_write32(cb_ea + 0, CELL_SAVEDATA_CBRESULT_OK_LAST);
        }
        return;
    }

    if (opd == OPD_LOAD_FIXED) {
        u32 listed = vm_read32(get_ea + 4);
        u32 list_ea = vm_read32(get_ea + 8);
        if (listed == 0 || !list_ea) {
            vm_write32(cb_ea + 0, (u32)CELL_SAVEDATA_CBRESULT_ERR_NODATA);
            return;
        }
        /* Continue picks the FIRST entry in the sorted list. */
        memcpy(vm_base + EA_FIXED_DIR, vm_base + list_ea, CELL_SAVEDATA_DIRNAME_SIZE);
        vm_write32(set_ea + 0, EA_FIXED_DIR);
        vm_write32(set_ea + 4, 0);
        vm_write32(set_ea + 8, 0);
        vm_write32(cb_ea + 0, CELL_SAVEDATA_CBRESULT_OK_NEXT);
        return;
    }

    if (opd == OPD_LOAD_STAT) {
        g_load_file_step = 0;
        memset(g_loaded_dir, 0, sizeof(g_loaded_dir));
        memcpy(g_loaded_dir, vm_base + get_ea + 32, CELL_SAVEDATA_DIRNAME_SIZE - 1);
        memset(g_loaded_subtitle, 0, sizeof(g_loaded_subtitle));
        memcpy(g_loaded_subtitle, vm_base + get_ea + 64 + 128, CELL_SAVEDATA_SYSP_SUBTITLE_SIZE - 1);
        vm_write32(cb_ea + 0, CELL_SAVEDATA_CBRESULT_OK_NEXT);
        return;
    }

    if (opd == OPD_LOAD_FILE) {
        if (g_load_file_step == 0) {
            memset(vm_base + EA_FILEBUF, 0, sizeof(g_loaded_payload));
            strcpy((char*)(vm_base + EA_FILENAME), "STATE");
            vm_write32(set_ea + 0, CELL_SAVEDATA_FILEOP_READ);
            vm_write32(set_ea + 8, CELL_SAVEDATA_FILETYPE_NORMALFILE);
            vm_write32(set_ea + 28, EA_FILENAME);
            vm_write32(set_ea + 32, 0);
            vm_write32(set_ea + 36, sizeof(g_loaded_payload) - 1);
            vm_write32(set_ea + 40, sizeof(g_loaded_payload) - 1);
            vm_write32(set_ea + 44, EA_FILEBUF);
            vm_write32(cb_ea + 0, CELL_SAVEDATA_CBRESULT_OK_NEXT);
            g_load_file_step = 1;
        } else {
            g_loaded_size = vm_read32(get_ea + 0);
            memset(g_loaded_payload, 0, sizeof(g_loaded_payload));
            if (g_loaded_size < sizeof(g_loaded_payload))
                memcpy(g_loaded_payload, vm_base + EA_FILEBUF, g_loaded_size);
            vm_write32(cb_ea + 0, CELL_SAVEDATA_CBRESULT_OK_LAST);
        }
        return;
    }

    assert(0 && "unexpected OPD");
}

static void setup_setlist_and_buf(const char* prefix)
{
    strcpy((char*)(vm_base + EA_PREFIX), prefix);
    vm_write32(EA_SETLIST + 0, CELL_SAVEDATA_SORTTYPE_MODIFIEDTIME);
    vm_write32(EA_SETLIST + 4, CELL_SAVEDATA_SORTORDER_DESCENT);
    vm_write32(EA_SETLIST + 8, EA_PREFIX);

    vm_write32(EA_SETBUF + 0, 10);
    vm_write32(EA_SETBUF + 4, 16);
    vm_write32(EA_SETBUF + 32, 10 * 48);
    vm_write32(EA_SETBUF + 36, EA_DIRBUF);
}

static s32 do_autosave(const char* dirName, const char* subtitle, const char* payload)
{
    g_save_subtitle = subtitle;
    g_save_payload = payload;
    strcpy((char*)(vm_base + EA_DIRNAME), dirName);
    return cellSaveDataAutoSave2(
        CELL_SAVEDATA_VERSION_CURRENT,
        (const char*)(uintptr_t)EA_DIRNAME,
        0,
        (CellSaveDataSetBuf*)(uintptr_t)EA_SETBUF,
        (CellSaveDataStatCallback)(uintptr_t)OPD_SAVE_STAT,
        (CellSaveDataFileCallback)(uintptr_t)OPD_SAVE_FILE,
        0, NULL);
}

static s32 do_continue(const char* prefix)
{
    setup_setlist_and_buf(prefix);
    return cellSaveDataListAutoLoad(
        CELL_SAVEDATA_VERSION_CURRENT,
        0,
        (CellSaveDataSetList*)(uintptr_t)EA_SETLIST,
        (CellSaveDataSetBuf*)(uintptr_t)EA_SETBUF,
        (CellSaveDataFixedCallback)(uintptr_t)OPD_LOAD_FIXED,
        (CellSaveDataStatCallback)(uintptr_t)OPD_LOAD_STAT,
        (CellSaveDataFileCallback)(uintptr_t)OPD_LOAD_FILE,
        0, NULL);
}

static void write_file_raw(const char* path, const char* data, size_t len)
{
    FILE* fp = fopen(path, "wb");
    assert(fp != NULL);
    if (len > 0) assert(fwrite(data, 1, len, fp) == len);
    fclose(fp);
}

static void set_mtime_future(const char* path, int seconds_ahead)
{
#ifdef _WIN32
    HANDLE h = CreateFileA(path, FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    assert(h != INVALID_HANDLE_VALUE);
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    ULARGE_INTEGER ui;
    ui.LowPart = ft.dwLowDateTime;
    ui.HighPart = ft.dwHighDateTime;
    ui.QuadPart += (ULONGLONG)seconds_ahead * 10000000ULL;
    ft.dwLowDateTime = ui.LowPart;
    ft.dwHighDateTime = ui.HighPart;
    assert(SetFileTime(h, NULL, NULL, &ft));
    CloseHandle(h);
#else
    (void)path; (void)seconds_ahead;
#endif
}

int main(int argc, char** argv)
{
    assert(argc == 2);
    const char* root = argv[1];

    vm_base = (uint8_t*)calloc(1, 0x00200000u);
    assert(vm_base != NULL);
    g_ps3_guest_caller = test_guest_caller;
    assert(cellSaveData_set_scratch_region(EA_SCRATCH, 0x00020000u) == CELL_OK);
    setup_setlist_and_buf("BLES00000_INFAMOUS_");

    /* 1. Normal new save, then Continue: that save is loaded */
    assert(do_autosave("BLES00000_INFAMOUS_0", "(Autosave) 1. Good Save", "GOOD_STATE_1") == CELL_OK);
    assert(do_continue("BLES00000_INFAMOUS_") == CELL_OK);
    assert(strcmp(g_loaded_dir, "BLES00000_INFAMOUS_0") == 0);
    assert(strcmp(g_loaded_subtitle, "(Autosave) 1. Good Save") == 0);
    assert(strcmp(g_loaded_payload, "GOOD_STATE_1") == 0);

    /* 2. Incomplete newest folders are skipped by Continue:
     *    - slot 1: only PARAM.SFO (newer mtime)
     *    - slot 2: PARAM.SFO + empty STATE (even newer mtime)
     *    - slot 3: only STATE, no PARAM.SFO (even newer mtime)
     *    Continue must still load slot 0 (the newest complete save). */
    char p[1024], f[1024];
    snprintf(p, sizeof(p), "%s/BLES00000_INFAMOUS_1", root);
    ensure_dirs(p);
    snprintf(f, sizeof(f), "%s/PARAM.SFO", p);
    write_file_raw(f, "TITLE=inFamous\nSUB_TITLE=Broken1\nDETAIL=x\nATTRIBUTE=0\nLIST_PARAM=\n", 67);
    set_mtime_future(f, 60);

    snprintf(p, sizeof(p), "%s/BLES00000_INFAMOUS_2", root);
    ensure_dirs(p);
    snprintf(f, sizeof(f), "%s/PARAM.SFO", p);
    write_file_raw(f, "TITLE=inFamous\nSUB_TITLE=Broken2\nDETAIL=x\nATTRIBUTE=0\nLIST_PARAM=\n", 67);
    set_mtime_future(f, 120);
    snprintf(f, sizeof(f), "%s/STATE", p);
    write_file_raw(f, "", 0);

    snprintf(p, sizeof(p), "%s/BLES00000_INFAMOUS_3", root);
    ensure_dirs(p);
    snprintf(f, sizeof(f), "%s/STATE", p);
    write_file_raw(f, "NO_SFO_STATE", 12);
    set_mtime_future(f, 180);

    assert(do_continue("BLES00000_INFAMOUS_") == CELL_OK);
    assert(strcmp(g_loaded_dir, "BLES00000_INFAMOUS_0") == 0);
    assert(strcmp(g_loaded_payload, "GOOD_STATE_1") == 0);

    /* 3a. A new save whose STATE cannot be written leaves NO PARAM.SFO.
     *     Simulate unwritable STATE by placing a directory named STATE in slot 4. */
    snprintf(p, sizeof(p), "%s/BLES00000_INFAMOUS_4/STATE", root);
    ensure_dirs(p);
    assert(do_autosave("BLES00000_INFAMOUS_4", "4. ShouldFail", "BAD") < 0);
    snprintf(f, sizeof(f), "%s/BLES00000_INFAMOUS_4/PARAM.SFO", root);
    {
        FILE* fp = fopen(f, "rb");
        assert(fp == NULL);
    }

    /* 3b. An overwritten save whose STATE cannot be written leaves the old
     *     STATE and PARAM.SFO untouched. */
#ifdef _WIN32
    {
        char state0[1024];
        snprintf(state0, sizeof(state0), "%s\\BLES00000_INFAMOUS_0\\STATE", root);
        HANDLE lock = CreateFileA(state0, GENERIC_READ, FILE_SHARE_READ, NULL,
                                  OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        assert(lock != INVALID_HANDLE_VALUE);
        s32 rc = do_autosave("BLES00000_INFAMOUS_0", "(Autosave) 9. OverwriteFail", "NEW_BAD_STATE");
        CloseHandle(lock);
        assert(rc < 0);

        assert(do_continue("BLES00000_INFAMOUS_") == CELL_OK);
        assert(strcmp(g_loaded_dir, "BLES00000_INFAMOUS_0") == 0);
        assert(strcmp(g_loaded_subtitle, "(Autosave) 1. Good Save") == 0);
        assert(strcmp(g_loaded_payload, "GOOD_STATE_1") == 0);
    }
#endif

    /* 4. Issue #9: with vm_base below 4 GB every guest address is translated,
     *    also one that is as high as vm_base itself. */
    {
        uint8_t* saved_vm = vm_base;
        vm_base = (uint8_t*)(uintptr_t)0x20000000ull;
        const char* guest_ea = (const char*)(uintptr_t)0x007E1234ull;
        const char* once = savedata_host_str(guest_ea);
        const char* high = savedata_host_str((const char*)(uintptr_t)0xD0163DE0ull);
        assert(once == (const char*)(uintptr_t)0x207E1234ull);
        assert(high == (const char*)(uintptr_t)0xF0163DE0ull);
        vm_base = saved_vm;
    }

#ifdef _WIN32
    /* 5. The same with real memory below 4 GB: AutoSave2 hands the name on to
     *    AutoSave, which must translate it once and find the right folder. */
    {
        uint8_t* saved_vm = vm_base;
        uint8_t* low = NULL;
        for (uintptr_t at = 0x20000000u; !low && at < 0x70000000u; at += 0x01000000u)
            low = (uint8_t*)VirtualAlloc((void*)at, 0x00200000u, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        assert(low != NULL);
        memcpy(low, vm_base, 0x00200000u);
        vm_base = low;
        assert(do_autosave("BLES00000_INFAMOUS_9", "(Autosave) 9. Low Memory", "GOOD_STATE_9") == CELL_OK);
        char low_dir[1200];
        snprintf(low_dir, sizeof(low_dir), "%s/BLES00000_INFAMOUS_9/STATE", root);
        FILE* lf = fopen(low_dir, "rb");
        assert(lf != NULL);
        fclose(lf);
        vm_base = saved_vm;
        VirtualFree(low, 0, MEM_RELEASE);
    }
#endif

    free(vm_base);
    printf("ALL CELLSAVEDATA TESTS OK\n");
    return 0;
}
'''


class SaveDataIOTest(unittest.TestCase):
    def test_atomic_writes_and_param_sfo(self):
        out = compile_and_run_c(self, C_IO_HARNESS, [], ["{WORK}"])
        self.assertIn("ALL SAVEDATA IO TESTS OK", out)

    def test_cellsavedata_autosave_and_continue(self):
        out = compile_and_run_c(
            self,
            C_CELLSAVEDATA_HARNESS,
            [],
            ["{WORK}"],
            env={"SAVEDATA_ROOT": "{WORK}"},
        )
        self.assertIn("ALL CELLSAVEDATA TESTS OK", out)


if __name__ == "__main__":
    unittest.main()
