// Settings stored in walkaround.ini next to the game exe.
#include "common.h"
#include "settings.h"
#include <stdio.h>
#include <stdlib.h>

Settings S;

void settings_defaults(Settings *s) {
    s->fly_speed = 8.0f;   s->fly_fast = 40.0f;
    s->walk_speed = 4.5f;  s->run_speed = 9.0f;
    s->jump = 6.0f;        s->gravity = 20.0f;  s->eye_height = 1.65f;
    s->mouse_sens = 1.0f;  s->invert_y = 0;
    s->key_menu = VK_F5;   s->key_fly = VK_F6;  s->key_walk = VK_F7;  s->key_debug = VK_F8;
    s->key_hud = VK_F9;     s->hide_hud = HUD_HIDE_OUT_OF_CAR;
    s->skip_intro = 1;
}

static const char *ini_path(void) {
    static char path[MAX_PATH];
    if (!path[0]) {
        HMODULE self;
        GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           (LPCSTR)ini_path, &self);
        GetModuleFileNameA(self, path, MAX_PATH);
        char *sl = strrchr(path, '\\');
        strcpy(sl ? sl + 1 : path, "walkaround.ini");
    }
    return path;
}

#define FLOATS(X) X(fly_speed) X(fly_fast) X(walk_speed) X(run_speed) X(jump) X(gravity) X(eye_height) X(mouse_sens)
#define INTS(X)   X(invert_y) X(hide_hud) X(skip_intro) X(key_menu) X(key_fly) X(key_walk) X(key_debug) X(key_hud)

void settings_load(void) {
    settings_defaults(&S);
    const char *p = ini_path();
    char buf[64];
#define LOADF(n) if (GetPrivateProfileStringA("walkaround", #n, "", buf, sizeof buf, p) && buf[0]) S.n = (float)atof(buf);
#define LOADI(n) S.n = (int)GetPrivateProfileIntA("walkaround", #n, S.n, p);
    FLOATS(LOADF)
    INTS(LOADI)
    LOG("settings loaded from %s", p);
}

void settings_save(void) {
    const char *p = ini_path();
    char buf[64];
#define SAVEF(n) snprintf(buf, sizeof buf, "%g", (double)S.n); WritePrivateProfileStringA("walkaround", #n, buf, p);
#define SAVEI(n) snprintf(buf, sizeof buf, "%d", S.n); WritePrivateProfileStringA("walkaround", #n, buf, p);
    FLOATS(SAVEF)
    INTS(SAVEI)
    LOG("settings saved");
}

const char *key_name(int vk) {
    static char buf[32];
    switch (vk) {
    case 0: return "(none)";
    case VK_F1: case VK_F2: case VK_F3: case VK_F4: case VK_F5: case VK_F6:
    case VK_F7: case VK_F8: case VK_F9: case VK_F10: case VK_F11: case VK_F12:
        snprintf(buf, sizeof buf, "F%d", vk - VK_F1 + 1); return buf;
    case VK_INSERT: return "Insert";   case VK_DELETE: return "Delete";
    case VK_HOME: return "Home";       case VK_END: return "End";
    case VK_PRIOR: return "Page Up";   case VK_NEXT: return "Page Down";
    case VK_PAUSE: return "Pause";     case VK_SCROLL: return "Scroll Lock";
    case VK_TAB: return "Tab";         case VK_CAPITAL: return "Caps Lock";
    case VK_NUMPAD0 ... VK_NUMPAD9: snprintf(buf, sizeof buf, "Num %d", vk - VK_NUMPAD0); return buf;
    }
    UINT sc = MapVirtualKeyA(vk, MAPVK_VK_TO_VSC);
    if (sc && GetKeyNameTextA((LONG)(sc << 16), buf, sizeof buf) > 0) return buf;
    snprintf(buf, sizeof buf, "VK 0x%02X", vk);
    return buf;
}
