"""Tests for Step 2 of handoff 002: atomic save writes and multi-line PARAM.SFO."""

import os
import subprocess
import sys
import tempfile
import unittest

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
VS_DEV_CMD = r"C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7\Tools\VsDevCmd.bat"

C_HARNESS = r'''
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

    /* 6. Temp file filter */
    assert(savedata_is_temp_file(".STATE.tmp") == 1);
    assert(savedata_is_temp_file(".PARAM.SFO.tmp") == 1);
    assert(savedata_is_temp_file(".hidden") == 1);
    assert(savedata_is_temp_file("STATE.tmp") == 1);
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


class SaveDataIOTest(unittest.TestCase):
    def test_atomic_writes_and_param_sfo(self):
        inc_sys = os.path.join(ROOT, "ps3recomp", "libs", "system")
        inc_emu = os.path.join(ROOT, "ps3recomp", "include")
        with tempfile.TemporaryDirectory(prefix="restrike-savedata-test-") as td:
            src = os.path.join(td, "test_io.c")
            exe = os.path.join(td, "test_io.exe" if os.name == "nt" else "test_io")
            work = os.path.join(td, "slot")
            os.makedirs(work)
            with open(src, "w", encoding="utf-8") as f:
                f.write(C_HARNESS)

            if os.name == "nt":
                bat = os.path.join(td, "build.cmd")
                with open(bat, "w", encoding="utf-8") as bf:
                    bf.write(
                        "@echo off\n"
                        f'call "{VS_DEV_CMD}" -arch=x64 -host_arch=x64 >nul 2>&1\n'
                        'if errorlevel 1 exit /b 1\n'
                        f'clang-cl /nologo /W4 /D_CRT_SECURE_NO_WARNINGS '
                        f'/I"{inc_sys}" /I"{inc_emu}" "{src}" /Fe:"{exe}"\n'
                    )
                comp = subprocess.run(["cmd", "/c", bat], cwd=td, capture_output=True, text=True)
            else:
                comp = subprocess.run(
                    ["cc", "-Wall", "-Wextra", f"-I{inc_sys}", f"-I{inc_emu}", src, "-o", exe],
                    cwd=td, capture_output=True, text=True,
                )
            self.assertEqual(comp.returncode, 0, msg=f"Compile failed:\n{comp.stdout}\n{comp.stderr}")

            run = subprocess.run([exe, work], cwd=td, capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, msg=f"Test binary failed:\n{run.stdout}\n{run.stderr}")
            self.assertIn("ALL SAVEDATA IO TESTS OK", run.stdout)


if __name__ == "__main__":
    unittest.main()
