// HUD hiding: the renderer draws its final 2D/overlay passes through RenderLayer (0x848310, thiscall, 3 args).
// We hook it and skip calls whose return address is one of the HUD call sites in the main render function.
#include "common.h"
#include "settings.h"

#define FN_RENDER_LAYER 0x00848310

// Call sites (return addresses) in the frame render function, with the layer offset they draw.
// Found with the "drawtrace" command (HUD quads are the last draws of a frame) and confirmed with screenshots:
// 0xc00 = Flapt UI (menus, song info, letterbox bars); 0xc80 + 0xd00 = in-game HUD (minimap, speedometer, texts).
typedef struct { DWORD ret; const char *name; } LayerSite;
static const LayerSite k_hud_sites[] = {
    { 0x0060e3f8, "layer 0xc00 (view 0x18): menus / Flapt UI" },
    { 0x0060e44e, "layer 0xc80 (view 0x19): in-game HUD" },
    { 0x0060e4a4, "layer 0xd00: in-game HUD" },
};
#define N_HUD_SITES (int)(sizeof k_hud_sites / sizeof k_hud_sites[0])

void *o_render_layer;
static volatile LONG g_counts[N_HUD_SITES + 1];
static DWORD g_extra_hidden[16];        // additional call sites hidden via command (experiments)

int hud_hidden(void) {
    return S.hide_hud == HUD_HIDE_ALWAYS || (S.hide_hud == HUD_HIDE_OUT_OF_CAR && P->mode != MODE_CAR);
}

int __cdecl layer_should_skip(DWORD ret) {
    for (int i = 0; i < N_HUD_SITES; i++)
        if (ret == k_hud_sites[i].ret) {
            InterlockedIncrement(&g_counts[i]);
            return hud_hidden() && (P->hud_mask & (1u << i)) != 0;
        }
    for (int i = 0; i < 16; i++) if (g_extra_hidden[i] && g_extra_hidden[i] == ret) return 1;
    return 0;
}

__asm__(
    ".globl _det_render_layer\n"
    "_det_render_layer:\n"
    "    movl (%esp), %eax\n"
    "    pushl %ecx\n"
    "    pushl %eax\n"
    "    call _layer_should_skip\n"
    "    addl $4, %esp\n"
    "    popl %ecx\n"
    "    testl %eax, %eax\n"
    "    jnz 1f\n"
    "    jmp *_o_render_layer\n"
    "1:  ret $12\n");
void det_render_layer(void);

int hud_startup(void) {
    o_render_layer = H->hook((void *)FN_RENDER_LAYER, 7, (void *)det_render_layer);
    if (!o_render_layer) { LOG("hud: hook failed"); return 1; }
    if (!P->hud_mask_set) { P->hud_mask = (1u << N_HUD_SITES) - 1; P->hud_mask_set = 1; }
    return 0;
}

// "hud" commands: "hud on|off" | "hud stats" | "hud mask <hex>" | "hud hide <retaddr>" | "hud show <retaddr>"
int hud_cmd(const char *a, const char *b) {
    if (!strcmp(a, "stats")) {
        for (int i = 0; i < N_HUD_SITES; i++) {
            LONG n = InterlockedExchange(&g_counts[i], 0);
            LOG("hud site %08lx %s: %ld calls since last stats, %s", k_hud_sites[i].ret, k_hud_sites[i].name, n,
                (P->hud_mask & (1u << i)) ? "hidden when HUD off" : "kept");
        }
        LOG("hide_hud=%d mask=%x", S.hide_hud, P->hud_mask);
    } else if (!strcmp(a, "off") || !strcmp(a, "on")) {
        S.hide_hud = !strcmp(a, "off") ? HUD_HIDE_ALWAYS : HUD_HIDE_NEVER;
        LOG("hide_hud = %d", S.hide_hud);
    } else if (!strcmp(a, "mask")) {
        P->hud_mask = strtoul(b, NULL, 16);
        LOG("hud mask = %x", P->hud_mask);
    } else if (!strcmp(a, "hide") || !strcmp(a, "show")) {
        DWORD r = strtoul(b, NULL, 16);
        for (int i = 0; i < 16; i++) {
            if (!strcmp(a, "show") && g_extra_hidden[i] == r) g_extra_hidden[i] = 0;
            if (!strcmp(a, "hide") && !g_extra_hidden[i]) { g_extra_hidden[i] = r; break; }
        }
        LOG("hud: %s %08lx", a, r);
    } else return 0;
    return 1;
}
