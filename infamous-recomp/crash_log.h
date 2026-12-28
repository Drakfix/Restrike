/* Crash report in the log (Windows). When the game dies of an error nobody handles (access violation and the like),
 * Windows only leaves an exit code. This writes where it happened to the err log first: the kind of error, the
 * address, the thread, registers, the machine code around the spot and the call stack with function names (taken from
 * inFamousRecomp.pdb next to the exe, which every install builds). Then Windows goes on as before (same exit code).
 * CRASH_LOG=0 turns it off. CRASH_LOG_TEST=<seconds> crashes on purpose, to check the report.
 * File names are written without their folders, so that a log does not show the player's user name. */
#pragma once
#include <stdarg.h>
#include <dbghelp.h>
#include <psapi.h>
namespace crash_log {
static volatile LONG s_busy;
struct Job { EXCEPTION_POINTERS* ep; DWORD tid; HANDLE thread; };

/* straight to the file handle: the crashed thread may hold the lock of stderr */
static void out(const char* f, ...)
{
    char b[1200]; va_list a; va_start(a, f); int n = vsnprintf(b, sizeof b, f, a); va_end(a);
    if (n < 0) return;
    if (n > (int)sizeof b - 1) n = (int)sizeof b - 1;
    DWORD w = 0; WriteFile((HANDLE)_get_osfhandle(2), b, (DWORD)n, &w, NULL);
}
static bool readable(const void* p, size_t n)
{
    MEMORY_BASIC_INFORMATION m;
    if (!VirtualQuery(p, &m, sizeof m) || m.State != MEM_COMMIT || (m.Protect & (PAGE_NOACCESS | PAGE_GUARD))) return false;
    return (const char*)p + n <= (const char*)m.BaseAddress + m.RegionSize;
}

typedef BOOL (WINAPI* SymInitialize_t)(HANDLE, PCSTR, BOOL);
typedef BOOL (WINAPI* SymFromAddr_t)(HANDLE, DWORD64, PDWORD64, PSYMBOL_INFO);
static SymFromAddr_t s_sym;

/* "module+offset (nearest function+offset)" */
static void place(const char* head, uintptr_t a)
{
    HMODULE h = NULL; char path[MAX_PATH] = "?"; const char* name = path;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (const char*)a, &h);
    if (!h) { out("%s %llX (in no module)\n", head, (unsigned long long)a); return; }
    if (GetModuleFileNameA(h, path, sizeof path)) { const char* s = strrchr(path, '\\'); if (s) name = s + 1; }
    alignas(SYMBOL_INFO) char buf[sizeof(SYMBOL_INFO) + 256]; SYMBOL_INFO* const si = (SYMBOL_INFO*)buf; DWORD64 d = 0;
    memset(buf, 0, sizeof buf); si->SizeOfStruct = sizeof *si; si->MaxNameLen = 255;
    if (s_sym && s_sym(GetCurrentProcess(), a, &d, si)) out("%s %s+%llX (%s+%llX)\n", head, name, (unsigned long long)(a - (uintptr_t)h), si->Name, (unsigned long long)d);
    else out("%s %s+%llX\n", head, name, (unsigned long long)(a - (uintptr_t)h));
}

static DWORD WINAPI report(LPVOID arg)
{
    const Job* const j = (const Job*)arg; const EXCEPTION_RECORD* const er = j->ep->ExceptionRecord; CONTEXT c = *j->ep->ContextRecord;
    out("\n[CRASH] code %08lX, thread %lu\n", er->ExceptionCode, j->tid);
    /* the plain facts first; everything below them could fail itself */
    out("[CRASH] rip %llX, exe base %llX, guest memory at %llX\n", (unsigned long long)c.Rip, (unsigned long long)(uintptr_t)GetModuleHandleA(NULL), (unsigned long long)(uintptr_t)vm_base);
    if ((er->ExceptionCode == EXCEPTION_ACCESS_VIOLATION || er->ExceptionCode == EXCEPTION_IN_PAGE_ERROR) && er->NumberParameters > 1) {
        const ULONG_PTR t = er->ExceptionInformation[0], a = er->ExceptionInformation[1], g = a - (uintptr_t)vm_base;
        out("[CRASH] %s address %llX", t == 0 ? "read from" : t == 1 ? "write to" : "ran code at", (unsigned long long)a);
        if (vm_base && a >= (uintptr_t)vm_base && g < VM_SIZE) out(" = game address %08llX: Windows gave no memory for it", (unsigned long long)g);
        out("\n");
    }
    out("[CRASH] rax %llX rbx %llX rcx %llX rdx %llX rsi %llX rdi %llX rbp %llX rsp %llX\n", c.Rax, c.Rbx, c.Rcx, c.Rdx, c.Rsi, c.Rdi, c.Rbp, c.Rsp);
    out("[CRASH] r8 %llX r9 %llX r10 %llX r11 %llX r12 %llX r13 %llX r14 %llX r15 %llX\n", c.R8, c.R9, c.R10, c.R11, c.R12, c.R13, c.R14, c.R15);
    if (readable((const void*)(c.Rip - 32), 64)) {   /* finds the spot in another build of the same version */
        char h[3 * 64 + 8]; int n = 0; const unsigned char* const p = (const unsigned char*)(c.Rip - 32);
        for (int i = 0; i < 64; i++) n += snprintf(h + n, sizeof h - n, i == 32 ? "|%02X" : " %02X", p[i]);
        out("[CRASH] code around rip:%s\n", h);
    }
    { MEMORYSTATUSEX m; m.dwLength = sizeof m; PROCESS_MEMORY_COUNTERS_EX pc; memset(&pc, 0, sizeof pc); DWORD hs = 0; GetProcessHandleCount(GetCurrentProcess(), &hs);
      K32GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS*)&pc, sizeof pc);
      if (GlobalMemoryStatusEx(&m)) out("[CRASH] memory: game %llu MB, free RAM %llu MB, free with page file %llu MB, %lu handles\n",
          (unsigned long long)(pc.PrivateUsage >> 20), m.ullAvailPhys >> 20, m.ullAvailPageFile >> 20, hs); }
    { PWSTR d = NULL; if (SUCCEEDED(GetThreadDescription(j->thread, &d)) && d) { if (*d) out("[CRASH] thread name %ls\n", d); LocalFree(d); } }
    if (HMODULE dh = LoadLibraryA("dbghelp.dll")) {
        const SymInitialize_t init = (SymInitialize_t)(void*)GetProcAddress(dh, "SymInitialize");
        char dir[MAX_PATH] = ""; if (GetModuleFileNameA(NULL, dir, sizeof dir)) { char* s = strrchr(dir, '\\'); if (s) *s = 0; }
        if (init && init(GetCurrentProcess(), dir, TRUE)) s_sym = (SymFromAddr_t)(void*)GetProcAddress(dh, "SymFromAddr");
    }
    place("[CRASH] at", c.Rip);
    for (int i = 0; i < 40; i++) {   /* the crashed thread waits in filter(), so its stack stands still */
        DWORD64 base = 0; const DWORD64 sp = c.Rsp;
        if (RUNTIME_FUNCTION* const rf = RtlLookupFunctionEntry(c.Rip, &base, NULL)) {
            void* hd = NULL; DWORD64 fr = 0; if (!readable((const void*)c.Rsp, 8)) break;
            RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, c.Rip, rf, &c, &hd, &fr, NULL);
        } else {                     /* a function without a frame, or a jump into nothing: the return address is on top */
            if (!readable((const void*)c.Rsp, 8)) break;
            c.Rip = *(const DWORD64*)c.Rsp; c.Rsp += 8;
        }
        if (!c.Rip || c.Rsp <= sp) break;
        place("[CRASH]   from", c.Rip);
    }
    out("[CRASH] end of the report\n");
    return 0;
}
static LONG WINAPI filter(EXCEPTION_POINTERS* ep)
{
    if (InterlockedExchange(&s_busy, 1)) { Sleep(15000); return EXCEPTION_CONTINUE_SEARCH; }   /* a second thread: the first one's report counts */
    static Job j; j.ep = ep; j.tid = GetCurrentThreadId();
    DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &j.thread, 0, FALSE, DUPLICATE_SAME_ACCESS);
    /* on a thread of its own: after a stack overflow there is no room left here */
    if (HANDLE t = CreateThread(NULL, 1 << 20, report, &j, 0, NULL)) WaitForSingleObject(t, 10000);
    return EXCEPTION_CONTINUE_SEARCH;
}
static DWORD WINAPI test(LPVOID s) { Sleep((DWORD)(uintptr_t)s * 1000); *(volatile int*)0x10 = 1; return 0; }
static void start(void)
{
    const char* e = getenv("CRASH_LOG"); if (e && *e == '0') return;
    SetUnhandledExceptionFilter(filter);
    e = getenv("CRASH_LOG_TEST"); if (e && atoi(e) > 0) CreateThread(NULL, 0, test, (LPVOID)(uintptr_t)atoi(e), 0, NULL);
}
} /* namespace crash_log */
