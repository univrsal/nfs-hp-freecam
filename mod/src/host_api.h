// Interface between the persistent loader (dinput8.dll) and the hot-reloadable logic DLL.
#pragma once
#include <windows.h>

#define WA_HOST_API_VERSION 1
#define WA_PERSIST_SIZE 0x10000

typedef struct HostApi {
    int version;
    void (*log)(const char *fmt, ...);
    HWND (*hwnd)(void);
    void *device;            // IDirect3DDevice9*
    // Persistent memory that survives logic reloads (zeroed at game start).
    // Logic should keep a magic/version header in it and reset if it doesn't match.
    void *persist;
    // Install (or re-target) a detour. `stolen` = number of bytes at `target` to relocate
    // (must cover whole instructions, >= 5, no relative branches/calls in them).
    // Returns the trampoline that calls the original code, or NULL on failure.
    // Hooks are owned by the loader: on logic unload they are reset to pass-through.
    void *(*hook)(void *target, int stolen, void *detour);
    void (*unhook)(void *target);   // make it pass-through again
} HostApi;

// Exports expected from walkaround_logic.dll:
//   int  __cdecl wa_startup(const HostApi *host);   // return 0 on success
//   void __cdecl wa_frame(void);                    // called once per Present
//   void __cdecl wa_shutdown(void);                 // undo patches (hooks are reset by the loader anyway)
typedef int  (__cdecl *wa_startup_t)(const HostApi *);
typedef void (__cdecl *wa_frame_t)(void);
typedef void (__cdecl *wa_shutdown_t)(void);
