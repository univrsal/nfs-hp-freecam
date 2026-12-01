// Hardware write-watchpoints ("find out what writes to this address") using DR0 on every thread.
// Results are logged as unique instruction addresses (EIP *after* the writing instruction) with hit counts.
#include "common.h"
#include <tlhelp32.h>

#define MAX_SITES 32
static volatile LONG g_siteAddr[MAX_SITES];
static volatile LONG g_siteHits[MAX_SITES];
static volatile LONG g_siteTid[MAX_SITES];
#define STACK_N 8
static DWORD g_siteStack[MAX_SITES][STACK_N];

// heuristic: a return address points into .text right after a call instruction
static int is_ret_addr(DWORD a) {
    if (a < 0x401005 || a >= 0x83a000) return 0;
    const BYTE *p = (const BYTE *)a;
    return p[-5] == 0xE8 || (p[-2] == 0xFF && (p[-1] & 0x38) == 0x10) || (p[-3] == 0xFF && (p[-2] & 0x38) == 0x10)
        || (p[-6] == 0xFF && (p[-5] & 0x38) == 0x10) || (p[-7] == 0xFF && (p[-6] & 0x38) == 0x10);
}

static void capture_stack(int site, DWORD esp) {
    int n = 0;
    for (DWORD *s = (DWORD *)esp; n < STACK_N && s < (DWORD *)esp + 512; s++)
        if (is_ret_addr(*s)) g_siteStack[site][n++] = *s;
}
static void *g_veh;
static DWORD g_watchAddr;
static DWORD g_watchUntil;
static char g_watchName[64];

static LONG CALLBACK veh_handler(EXCEPTION_POINTERS *ep) {
    if (ep->ExceptionRecord->ExceptionCode != EXCEPTION_SINGLE_STEP) return EXCEPTION_CONTINUE_SEARCH;
    CONTEXT *c = ep->ContextRecord;
    // Wine's WoW64 may not report Dr6; while a watch is active treat any single-step as ours.
    if (!(c->Dr6 & 0xF) && !g_watchAddr) return EXCEPTION_CONTINUE_SEARCH;
    c->EFlags &= ~0x100u;
    LONG eip = (LONG)c->Eip;
    for (int i = 0; i < MAX_SITES; i++) {
        LONG cur = g_siteAddr[i];
        if (cur == 0) {
            if (InterlockedCompareExchange(&g_siteAddr[i], eip, 0) == 0) {
                g_siteTid[i] = (LONG)GetCurrentThreadId();
                capture_stack(i, c->Esp);
                InterlockedIncrement(&g_siteHits[i]);
                break;
            }
            cur = g_siteAddr[i];
        }
        if (cur == eip) { InterlockedIncrement(&g_siteHits[i]); break; }
    }
    c->Dr6 = 0;
    return EXCEPTION_CONTINUE_EXECUTION;
}

typedef struct { DWORD addr; int enable; } DrJob;

static DWORD WINAPI dr_worker(LPVOID arg) {
    DrJob *job = (DrJob *)arg;
    DWORD self = GetCurrentThreadId(), pid = GetCurrentProcessId();
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    THREADENTRY32 te = { .dwSize = sizeof te };
    int n = 0;
    for (BOOL ok = Thread32First(snap, &te); ok; ok = Thread32Next(snap, &te)) {
        if (te.th32OwnerProcessID != pid || te.th32ThreadID == self) continue;
        HANDLE t = OpenThread(THREAD_GET_CONTEXT | THREAD_SET_CONTEXT | THREAD_SUSPEND_RESUME, FALSE, te.th32ThreadID);
        if (!t) continue;
        SuspendThread(t);
        CONTEXT c = { .ContextFlags = CONTEXT_DEBUG_REGISTERS };
        if (GetThreadContext(t, &c)) {
            if (job->enable) {
                c.Dr0 = job->addr;
                c.Dr7 = (c.Dr7 & ~0x000F0003u) | 0x1u /*L0*/ | (0x1u << 16) /*RW0=write*/ | (0x3u << 18) /*LEN0=4*/;
            } else {
                c.Dr0 = 0;
                c.Dr7 &= ~0x000F0003u;
            }
            c.Dr6 = 0;
            if (SetThreadContext(t, &c)) n++;
        }
        ResumeThread(t);
        CloseHandle(t);
    }
    CloseHandle(snap);
    LOG("watch: %s DR0 on %d threads", job->enable ? "set" : "cleared", n);
    return 0;
}

static void set_drs(DWORD addr, int enable) {
    static DrJob job;
    job.addr = addr; job.enable = enable;
    HANDLE t = CreateThread(NULL, 0, dr_worker, &job, 0, NULL);
    if (t) { WaitForSingleObject(t, 5000); CloseHandle(t); }
}

void watch_start(const char *name, void *addr, DWORD ms) {
    if (g_watchAddr) return;
    memset((void *)g_siteAddr, 0, sizeof g_siteAddr);
    memset((void *)g_siteHits, 0, sizeof g_siteHits);
    memset(g_siteStack, 0, sizeof g_siteStack);
    if (!g_veh) g_veh = AddVectoredExceptionHandler(1, veh_handler);
    g_watchAddr = (DWORD)addr & ~3u;
    lstrcpynA(g_watchName, name, sizeof g_watchName);
    g_watchUntil = GetTickCount() + ms;
    LOG("watch: writes to %s @%08lx for %lu ms", name, g_watchAddr, ms);
    set_drs(g_watchAddr, 1);
}

static void watch_report(void) {
    set_drs(0, 0);
    LOG("watch report for %s @%08lx:", g_watchName, g_watchAddr);
    for (int i = 0; i < MAX_SITES && g_siteAddr[i]; i++)
    {
        DWORD *st = g_siteStack[i];
        LOG("  after-eip %08lx  hits %ld  tid %ld  stack %08lx %08lx %08lx %08lx %08lx %08lx %08lx %08lx",
            (unsigned long)g_siteAddr[i], g_siteHits[i], g_siteTid[i], st[0], st[1], st[2], st[3], st[4], st[5], st[6], st[7]);
    }
    g_watchAddr = 0;
}

void watch_frame(void) {
    if (g_watchAddr && (LONG)(GetTickCount() - g_watchUntil) >= 0) watch_report();
}

void watch_shutdown(void) {
    if (g_watchAddr) watch_report();
    if (g_veh) { RemoveVectoredExceptionHandler(g_veh); g_veh = NULL; }
}
