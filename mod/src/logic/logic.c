// Hot-reloadable mod logic.
#include "common.h"

const HostApi *H;
Persist *P;
static SHORT g_prevKeys[256];
static unsigned g_frames;

static int focused(void) { return GetForegroundWindow() == H->hwnd(); }

int key_down(int vk) { return focused() && (GetAsyncKeyState(vk) & 0x8000); }

int key_pressed(int vk) {
    SHORT s = GetAsyncKeyState(vk);
    int down = (s & 0x8000) != 0, was = (g_prevKeys[vk] & 0x8000) != 0;
    g_prevKeys[vk] = s;
    return down && !was && focused();
}

void probe_frame(void);
void watch_frame(void);
void watch_shutdown(void);
void cmd_frame(void);
int freecam_startup(void);
void ui_frame(void);
void ui_shutdown(void);
void drawtrace_frame(void);
void shot_frame(int late);
int hud_startup(void);
int boot_startup(void);
void drawtrace_shutdown(void);
#include "settings.h"
void freecam_frame(void);


__declspec(dllexport) int __cdecl wa_startup(const HostApi *host) {
    if (host->version != WA_HOST_API_VERSION) return 1;
    H = host;
    P = (Persist *)host->persist;
    if (P->magic != PERSIST_MAGIC) {
        memset(P, 0, sizeof *P);
        P->magic = PERSIST_MAGIC;
    }
    P->reloads++;
    // prime key states so a held key doesn't fire on reload
    for (int i = 0; i < 256; i++) g_prevKeys[i] = GetAsyncKeyState(i);
    settings_load();
    if (freecam_startup() != 0) return 2;
    if (hud_startup() != 0) return 3;
    if (boot_startup() != 0) return 4;
    LOG("logic startup #%u (built " __DATE__ " " __TIME__ ")", P->reloads);
    return 0;
}

__declspec(dllexport) void __cdecl wa_frame(void) {
    g_frames++;
    probe_frame();
    watch_frame();
    cmd_frame();
    shot_frame(0);       // capture the game frame before our UI is drawn
    drawtrace_frame();   // before our own UI draws, so the trace ends with the game's last draw
    ui_frame();      // before the player so a menu toggle takes effect this frame
    shot_frame(1);   // "shot ui:<name>": includes our UI
    freecam_frame();
}

__declspec(dllexport) void __cdecl wa_shutdown(void) {
    watch_shutdown();
    ui_shutdown();
    drawtrace_shutdown();
    LOG("logic shutdown after %u frames", g_frames);
}

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID res) {
    (void)inst; (void)reason; (void)res;
    return TRUE;
}
