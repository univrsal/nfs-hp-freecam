// NFS Hot Pursuit (2010) "walkaround" mod — persistent loader, built as a dinput8.dll proxy.
// Responsibilities: forward dinput8, hook D3D9 Present, own all code hooks, and hot-reload
// walkaround_logic.dll whenever the file changes on disk.
#define WIN32_LEAN_AND_MEAN
#define CINTERFACE
#define COBJMACROS
#include <windows.h>
#include <d3d9.h>
#include <stdio.h>
#include <stdarg.h>
#include "game.h"
#include "host_api.h"

// ---------------------------------------------------------------- logging
static FILE *g_log;
static CRITICAL_SECTION g_logLock;
static void wlog(const char *fmt, ...) {
    if (!g_log) return;
    EnterCriticalSection(&g_logLock);
    SYSTEMTIME t; GetLocalTime(&t);
    fprintf(g_log, "[%02d:%02d:%02d.%03d] ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    va_list ap; va_start(ap, fmt); vfprintf(g_log, fmt, ap); va_end(ap);
    fputc('\n', g_log); fflush(g_log);
    LeaveCriticalSection(&g_logLock);
}

// ---------------------------------------------------------------- dinput8 forwarding
typedef HRESULT (WINAPI *DI8Create_t)(HINSTANCE, DWORD, REFIID, LPVOID *, LPUNKNOWN);
static HMODULE g_realDI8;
static FARPROC real_proc(const char *name) {
    if (!g_realDI8) {
        char path[MAX_PATH];
        GetSystemDirectoryA(path, MAX_PATH);
        strcat(path, "\\dinput8.dll");
        g_realDI8 = LoadLibraryA(path);
        if (!g_realDI8) wlog("FATAL: could not load %s", path);
    }
    return g_realDI8 ? GetProcAddress(g_realDI8, name) : NULL;
}
__declspec(dllexport) HRESULT WINAPI DirectInput8Create(HINSTANCE h, DWORD v, REFIID r, LPVOID *o, LPUNKNOWN u) {
    return ((DI8Create_t)real_proc("DirectInput8Create"))(h, v, r, o, u);
}
__declspec(dllexport) HRESULT WINAPI DllCanUnloadNow(void) {
    FARPROC p = real_proc("DllCanUnloadNow"); return p ? ((HRESULT (WINAPI *)(void))p)() : S_FALSE;
}
__declspec(dllexport) HRESULT WINAPI DllGetClassObject(REFCLSID c, REFIID r, LPVOID *o) {
    FARPROC p = real_proc("DllGetClassObject");
    return p ? ((HRESULT (WINAPI *)(REFCLSID, REFIID, LPVOID *))p)(c, r, o) : E_FAIL;
}
__declspec(dllexport) HRESULT WINAPI DllRegisterServer(void) { return E_NOTIMPL; }
__declspec(dllexport) HRESULT WINAPI DllUnregisterServer(void) { return E_NOTIMPL; }

// ---------------------------------------------------------------- patch helpers
static void *patch_ptr(void **slot, void *value) {
    DWORD old; void *prev = *slot;
    VirtualProtect(slot, sizeof(void *), PAGE_READWRITE, &old);
    *slot = value;
    VirtualProtect(slot, sizeof(void *), old, &old);
    return prev;
}

// ---------------------------------------------------------------- code hooks (owned by loader)
// Layout per hook (in an executable block that is never freed):
//   dispatch:   jmp dword [slot]          ; target's first bytes jump here
//   trampoline: <stolen bytes> ; jmp target+stolen
// slot = logic detour while logic is loaded, = trampoline otherwise.
#define MAX_HOOKS 64
typedef struct Hook {
    BYTE *target;
    int stolen;
    BYTE *mem;          // dispatch + trampoline
    void *volatile slot;
    BYTE orig[16];
} Hook;
static Hook g_hooks[MAX_HOOKS];
static int g_nhooks;

static Hook *find_hook(void *target) {
    for (int i = 0; i < g_nhooks; i++) if (g_hooks[i].target == target) return &g_hooks[i];
    return NULL;
}

static void *host_hook(void *target, int stolen, void *detour) {
    Hook *h = find_hook(target);
    if (h) {
        if (h->stolen != stolen) { wlog("hook %p: stolen size mismatch", target); return NULL; }
        InterlockedExchangePointer((void **)&h->slot, detour);
        return h->mem + 8;
    }
    if (g_nhooks >= MAX_HOOKS || stolen < 5 || stolen > 16) return NULL;
    BYTE *t = (BYTE *)target;
    // refuse obviously unsafe stolen bytes (rel jmp/call opcodes at the start of the region)
    if (t[0] == 0xE8 || t[0] == 0xE9 || t[0] == 0xEB) { wlog("hook %p: starts with relative branch", target); return NULL; }
    h = &g_hooks[g_nhooks];
    h->target = t; h->stolen = stolen;
    memcpy(h->orig, t, stolen);
    h->mem = VirtualAlloc(NULL, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!h->mem) return NULL;
    BYTE *d = h->mem;
    // dispatch: FF 25 <abs addr of slot>
    d[0] = 0xFF; d[1] = 0x25; *(void ***)(d + 2) = (void **)&h->slot;
    d[6] = 0xCC; d[7] = 0xCC;
    BYTE *tr = d + 8;
    memcpy(tr, t, stolen);
    tr[stolen] = 0xE9; *(INT32 *)(tr + stolen + 1) = (INT32)((t + stolen) - (tr + stolen + 5));
    h->slot = detour;
    DWORD old;
    VirtualProtect(t, stolen, PAGE_EXECUTE_READWRITE, &old);
    t[0] = 0xE9; *(INT32 *)(t + 1) = (INT32)(d - (t + 5));
    for (int i = 5; i < stolen; i++) t[i] = 0x90;
    VirtualProtect(t, stolen, old, &old);
    FlushInstructionCache(GetCurrentProcess(), t, stolen);
    g_nhooks++;
    wlog("hooked %p (%d bytes)", target, stolen);
    return tr;
}

static void host_unhook(void *target) {
    Hook *h = find_hook(target);
    if (h) InterlockedExchangePointer((void **)&h->slot, h->mem + 8);
}

static void reset_all_hooks(void) {
    for (int i = 0; i < g_nhooks; i++) InterlockedExchangePointer((void **)&g_hooks[i].slot, g_hooks[i].mem + 8);
}

// ---------------------------------------------------------------- logic DLL hot reload
static HostApi g_api;
static char g_dir[MAX_PATH];          // game directory with trailing backslash
static HMODULE g_logic;
static wa_frame_t g_logicFrame;
static wa_shutdown_t g_logicShutdown;
static FILETIME g_logicTime;
static unsigned g_loadCounter;
static HWND g_hwnd;

static HWND host_hwnd(void) { return g_hwnd; }

static void unload_logic(void) {
    if (!g_logic) return;
    if (g_logicShutdown) g_logicShutdown();
    reset_all_hooks();
    g_logicFrame = NULL; g_logicShutdown = NULL;
    Sleep(1);  // give other threads a moment to leave detours (they now dispatch to trampolines)
    FreeLibrary(g_logic);
    g_logic = NULL;
}

static void load_logic(void) {
    char src[MAX_PATH], dst[MAX_PATH];
    snprintf(src, sizeof src, "%swalkaround_logic.dll", g_dir);
    // load a uniquely named copy so the build can overwrite the original at any time
    snprintf(dst, sizeof dst, "%swalkaround_logic.loaded%u.dll", g_dir, g_loadCounter++ % 4);
    if (!CopyFileA(src, dst, FALSE)) { wlog("reload: copy failed (%lu)", GetLastError()); return; }
    HMODULE m = LoadLibraryA(dst);
    if (!m) { wlog("reload: LoadLibrary failed (%lu)", GetLastError()); return; }
    wa_startup_t st = (wa_startup_t)GetProcAddress(m, "wa_startup");
    wa_frame_t fr = (wa_frame_t)GetProcAddress(m, "wa_frame");
    wa_shutdown_t sd = (wa_shutdown_t)GetProcAddress(m, "wa_shutdown");
    if (!st || !fr || !sd) { wlog("reload: missing exports"); FreeLibrary(m); return; }
    g_logic = m; g_logicShutdown = sd;
    int rc = st(&g_api);
    if (rc != 0) { wlog("reload: wa_startup failed (%d)", rc); unload_logic(); return; }
    g_logicFrame = fr;
    wlog("logic loaded (%s)", dst);
}

static void poll_logic(void) {
    static DWORD lastCheck;
    DWORD now = GetTickCount();
    if (now - lastCheck < 500) return;
    lastCheck = now;
    char src[MAX_PATH];
    snprintf(src, sizeof src, "%swalkaround_logic.dll", g_dir);
    WIN32_FILE_ATTRIBUTE_DATA a;
    if (!GetFileAttributesExA(src, GetFileExInfoStandard, &a)) return;
    if (CompareFileTime(&a.ftLastWriteTime, &g_logicTime) == 0) return;
    // wait until the file is fully written (not locked, size stable for one poll)
    HANDLE f = CreateFileA(src, GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return;
    CloseHandle(f);
    g_logicTime = a.ftLastWriteTime;
    wlog("logic changed on disk -> reloading");
    unload_logic();
    load_logic();
}

// ---------------------------------------------------------------- D3D9 hooks
typedef HRESULT (STDMETHODCALLTYPE *Present_t)(IDirect3DDevice9 *, const RECT *, const RECT *, HWND, const RGNDATA *);
typedef HRESULT (STDMETHODCALLTYPE *CreateDevice_t)(IDirect3D9 *, UINT, D3DDEVTYPE, HWND, DWORD, D3DPRESENT_PARAMETERS *, IDirect3DDevice9 **);
typedef IDirect3D9 *(WINAPI *D3DCreate9_t)(UINT);

static Present_t o_Present;
static CreateDevice_t o_CreateDevice;
static D3DCreate9_t o_Direct3DCreate9;

static HRESULT STDMETHODCALLTYPE hk_Present(IDirect3DDevice9 *dev, const RECT *a, const RECT *b, HWND w, const RGNDATA *r) {
    g_api.device = dev;
    poll_logic();
    if (g_logicFrame) g_logicFrame();
    return o_Present(dev, a, b, w, r);
}

static HRESULT STDMETHODCALLTYPE hk_CreateDevice(IDirect3D9 *d3d, UINT ad, D3DDEVTYPE t, HWND w, DWORD f,
                                                 D3DPRESENT_PARAMETERS *pp, IDirect3DDevice9 **out) {
    HRESULT hr = o_CreateDevice(d3d, ad, t, w, f, pp, out);
    wlog("CreateDevice hr=%08lx hwnd=%p windowed=%d %ux%u", hr, (void *)w, pp ? pp->Windowed : -1,
         pp ? pp->BackBufferWidth : 0, pp ? pp->BackBufferHeight : 0);
    if (SUCCEEDED(hr) && *out && !o_Present) {
        g_hwnd = w ? w : (pp ? pp->hDeviceWindow : NULL);
        void **vt = *(void ***)*out;
        o_Present = (Present_t)patch_ptr(&vt[17], (void *)hk_Present);
        wlog("hooked Present (vtable %p)", (void *)vt);
    }
    return hr;
}

static IDirect3D9 *WINAPI hk_Direct3DCreate9(UINT sdk) {
    IDirect3D9 *d3d = o_Direct3DCreate9(sdk);
    wlog("Direct3DCreate9(%u) -> %p", sdk, (void *)d3d);
    if (d3d && !o_CreateDevice) {
        void **vt = *(void ***)d3d;
        o_CreateDevice = (CreateDevice_t)patch_ptr(&vt[16], (void *)hk_CreateDevice);
    }
    return d3d;
}

// ---------------------------------------------------------------- entry
static BOOL check_exe(void) {
    BYTE *base = (BYTE *)GetModuleHandleA(NULL);
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
    return base == (BYTE *)0x400000 && nt->FileHeader.TimeDateStamp == NFS11_TIMESTAMP;
}

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID res) {
    (void)res;
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(inst);
        InitializeCriticalSection(&g_logLock);
        GetModuleFileNameA(inst, g_dir, MAX_PATH);
        char *slash = strrchr(g_dir, '\\');
        if (slash) slash[1] = 0; else g_dir[0] = 0;
        char path[MAX_PATH];
        snprintf(path, sizeof path, "%swalkaround.log", g_dir);
        g_log = fopen(path, "w");
        wlog("walkaround loader loaded");
        if (!check_exe()) { wlog("unexpected NFS11.exe version - mod disabled"); return TRUE; }
        g_api.version = WA_HOST_API_VERSION;
        g_api.log = wlog;
        g_api.hwnd = host_hwnd;
        g_api.persist = VirtualAlloc(NULL, WA_PERSIST_SIZE, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        g_api.hook = host_hook;
        g_api.unhook = host_unhook;
        o_Direct3DCreate9 = (D3DCreate9_t)patch_ptr((void **)IAT_Direct3DCreate9, (void *)hk_Direct3DCreate9);
        wlog("patched IAT Direct3DCreate9 (real %p)", (void *)o_Direct3DCreate9);
    }
    return TRUE;
}
