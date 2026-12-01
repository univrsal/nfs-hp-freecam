// Boot flow: skips the intro / press-start / Autolog login screens by steering the frontend state machine
// (HSM, data in GAMELOGIC/HSMDATA.BNDL), and traces it for RE ("hsm trace on").
//
// Runtime model (NFS11 1.0.5.0):
//   0x4e54c0  Behaviour::SpawnChild(this = parent behaviour, const Action *a)     thiscall, ret 4
//   Action (0x18 bytes, in HSM data):   +0x08 target node CgsID (u64), +0x10 display name (char *)
//   Behaviour: +0x08 node id, +0x18 first child, +0x1c next sibling, +0x24 node data,
//              +0x28 action it was spawned from, +0x2c phase (3 = finished), +0x30 exit event (CgsID)
//   Node data: +0x00 behaviour type CgsID (HSB_PLAYMOV, WAIT4TIME, ...)
//              +0x10 on-enter table  {u64 event; int type; Action *acts; int n; int pad}[+0x14]   (0x18 each)
//              +0x18 child table     {u64 child id; Trans *t; int n; int pad[2]}[+0x1c]          (0x18 each)
//   Trans (0x20): +0x00 parent exit event, +0x08 child exit event, +0x10 type (1 = spawn acts, 2 = exit parent),
//                 +0x14 Action *acts, +0x18 n
// When a child finishes, its parent looks up the child's exit event in the child table entry for the child's
// action id (behaviour+0x28 -> +8) and runs that transition. So when we spawn a different sibling than the data
// asked for (using a real Action from the parent's own tables), the rest of the flow continues from that sibling
// exactly as if it had been entered normally.
#include "common.h"
#include "settings.h"
#include <stdio.h>
#include <string.h>

#define FN_HSM_SPAWN 0x004e54c0

typedef unsigned long long u64;

// CgsID: up to 12 chars packed base 40, most significant first.
void cgsid_str(u64 v, char out[13]) {
    static const char A[] = " -/0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ_";
    for (int i = 11; i >= 0; i--) { out[i] = A[v % 40]; v /= 40; }
    out[12] = 0;
    for (int i = 11; i >= 0 && out[i] == ' '; i--) out[i] = 0;
}

static u64 cgsid(const char *s) {
    static const char A[] = " -/0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ_";
    u64 v = 0;
    for (int i = 0; i < 12; i++) {
        const char *p = *s ? strchr(A, *s++) : NULL;
        v = v * 40 + (p ? (u64)(p - A) : 0);
    }
    return v;
}

static const char *act_name(BYTE *act) {
    const char *n = act ? *(const char **)(act + 0x10) : NULL;
    return (n && !IsBadReadPtr(n, 1)) ? n : "?";
}
static const char *beh_name(BYTE *beh) { return beh ? act_name(*(BYTE **)(beh + 0x28)) : "-"; }

// Find a real Action record targeting `id` among the parent's on-enter actions and child transitions.
static BYTE *find_action(BYTE *parent, u64 id) {
    BYTE *node = *(BYTE **)(parent + 0x24);
    if (!node) return NULL;
    BYTE *e = *(BYTE **)(node + 0x10);
    for (int i = 0; e && i < *(int *)(node + 0x14); i++, e += 0x18) {
        BYTE *a = *(BYTE **)(e + 0x0c);
        for (int k = 0; a && k < *(int *)(e + 0x10); k++, a += 0x18)
            if (*(u64 *)(a + 8) == id) return a;
    }
    BYTE *c = *(BYTE **)(node + 0x18);
    for (int i = 0; c && i < *(int *)(node + 0x1c); i++, c += 0x18) {
        BYTE *t = *(BYTE **)(c + 8);
        for (int j = 0; t && j < *(int *)(c + 0x0c); j++, t += 0x20) {
            BYTE *a = *(BYTE **)(t + 0x14);
            for (int k = 0; a && k < *(int *)(t + 0x18); k++, a += 0x18)
                if (*(u64 *)(a + 8) == id) return a;
        }
    }
    return NULL;
}

// Log the transitions a child has inside its parent: "on EVENT -> targets" (trace only).
static void log_transitions(BYTE *parent, u64 child) {
    BYTE *node = *(BYTE **)(parent + 0x24);
    BYTE *c = node ? *(BYTE **)(node + 0x18) : NULL;
    for (int i = 0; c && i < *(int *)(node + 0x1c); i++, c += 0x18) {
        if (*(u64 *)c != child) continue;
        BYTE *t = *(BYTE **)(c + 8);
        for (int j = 0; t && j < *(int *)(c + 0x0c); j++, t += 0x20) {
            char ev[13], pev[13], line[512];
            cgsid_str(*(u64 *)(t + 8), ev);
            cgsid_str(*(u64 *)t, pev);
            int type = *(int *)(t + 0x10), n = snprintf(line, sizeof line, "hsm:     on %s:", ev);
            if (type == 2) n += snprintf(line + n, sizeof line - n, " exit parent with %s", pev);
            BYTE *a = *(BYTE **)(t + 0x14);
            for (int k = 0; a && k < *(int *)(t + 0x18) && n < (int)sizeof line - 1; k++, a += 0x18) {
                char id[13];
                cgsid_str(*(u64 *)(a + 8), id);
                n += snprintf(line + n, sizeof line - n, " -> '%s' [%s]", act_name(a), id);
            }
            LOG("%s", line);
        }
    }
}

// ---- skip rules: when the HSM is about to enter `from`, enter sibling `to` instead.
typedef struct { const char *from, *to, *why; } Redirect;
static const Redirect k_redirects[] = {
    // Intro sequence: the press-start prompt normally waits ~30 s of intro movies.
    { "743001", "743002", "intro: go straight to Press Start" },
    // Autosave warning screen (waits for a key) -> what it leads to once dismissed.
    { "220882", "249504", "autosave warning" },
    // Autolog: after the silent login fails the game opens the EA account login form.
    // Take the path the game uses when that form is cancelled (offline).
    { "623392", "623908", "Autolog login form -> cancel login (offline)" },
    // "Need for Speed World" advert page shown after an offline start.
    { "885039", "885041", "NFS World advert" },
};
#define N_REDIRECTS (int)(sizeof k_redirects / sizeof k_redirects[0])

// Entered after the startup screens (main menu flow). From then on nothing is skipped, so e.g. F1 "Connect"
// in the main menu still gets a real login form.
#define ID_IN_GAME "251013"

static int g_trace;

typedef void (__fastcall *spawn_t)(BYTE *self, void *edx, BYTE *action);
static spawn_t o_spawn;

static void __fastcall det_spawn(BYTE *self, void *edx, BYTE *action) {
    u64 nid = *(u64 *)(action + 8);
    if (nid == cgsid(ID_IN_GAME) && !P->boot_done) { P->boot_done = 1; LOG("boot: startup done"); }
    if (S.skip_intro && !P->boot_done) {
        for (int i = 0; i < N_REDIRECTS; i++) {
            if (nid != cgsid(k_redirects[i].from)) continue;
            BYTE *to = find_action(self, cgsid(k_redirects[i].to));
            if (to) {
                LOG("boot: skip '%s' -> '%s' (%s)", act_name(action), act_name(to), k_redirects[i].why);
                action = to;
                nid = *(u64 *)(action + 8);
            } else {
                LOG("boot: no sibling %s for '%s', not skipping", k_redirects[i].to, act_name(action));
            }
            break;
        }
    }
    o_spawn(self, edx, action);

    if (g_trace) {
        char id[13], type[13] = "?";
        cgsid_str(nid, id);
        BYTE *c = *(BYTE **)(self + 0x18);   // the new behaviour is appended as the last child
        while (c && *(BYTE **)(c + 0x1c)) c = *(BYTE **)(c + 0x1c);
        if (c && *(BYTE **)(c + 0x24)) cgsid_str(**(u64 **)(c + 0x24), type);
        LOG("hsm: enter '%s' [%s %s] parent '%s'", act_name(action), id, type, beh_name(self));
        log_transitions(self, nid);
    }
}

// Press Start (HSB_P1BIND) can't be skipped by redirection: it binds whichever device pressed Start as player 1.
// While it waits, the input manager polls FindDeviceWithStartPressed(GUID *out, flag) every frame
// (thiscall, ret 8; only call site is the player-binding update at 0x752e43). When nothing was pressed,
// answer "the system keyboard", which binds the keyboard exactly like pressing Enter does.
#define FN_FIND_START_DEVICE 0x0074dd90
static const GUID k_sys_keyboard = { 0x6F1D2B61, 0xD5A0, 0x11CF, { 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00 } };

typedef int (__fastcall *find_dev_t)(void *self, void *edx, GUID *out, int flag);
static find_dev_t o_find_dev;

static int __fastcall det_find_dev(void *self, void *edx, GUID *out, int flag) {
    int r = o_find_dev(self, edx, out, flag);
    if (r) {
        LOG("boot: Press Start answered by device {%08lx-%04x-%04x-%02x%02x-...}",
            out->Data1, out->Data2, out->Data3, out->Data4[0], out->Data4[1]);
    } else if (S.skip_intro && !P->boot_done) {
        *out = k_sys_keyboard;
        LOG("boot: Press Start -> binding the keyboard as player 1");
        r = 1;
    }
    return r;
}

// "hsm trace on|off"
int boot_cmd(const char *a, const char *b) {
    if (strcmp(a, "trace")) return 0;
    g_trace = !strcmp(b, "on");
    LOG("hsm trace %s", g_trace ? "on" : "off");
    return 1;
}

int boot_startup(void) {
    char ini[MAX_PATH];
    GetModuleFileNameA(NULL, ini, MAX_PATH);
    char *sl = strrchr(ini, '\\');
    strcpy(sl ? sl + 1 : ini, "walkaround.ini");
    g_trace = GetPrivateProfileIntA("debug", "hsm_trace", 0, ini);
    o_spawn = (spawn_t)H->hook((void *)FN_HSM_SPAWN, 7, (void *)det_spawn);
    o_find_dev = (find_dev_t)H->hook((void *)FN_FIND_START_DEVICE, 9, (void *)det_find_dev);
    if (!o_spawn || !o_find_dev) { LOG("boot: hook failed"); return 1; }
    return 0;
}
