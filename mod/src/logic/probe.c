// Diagnostics: F8 = one-off dump, F9 = toggle periodic logging of player car transforms.
#include "common.h"

void freecam_debug(void);
void probe_dump(const char *tag) {
    freecam_debug();
    int vi = player_vehicle_index();
    BYTE *veh = vehicle_obj(vi);
    BYTE *body = phys_body(vi);
    float *vp = veh ? (float *)(veh + VEH_MATRIX + 0x30) : NULL;
    float *bp = body ? (float *)(body + BODY_MATRIX + 0x30) : NULL;
    float *bv = body ? (float *)(body + BODY_LINVEL) : NULL;
    float *w0 = veh ? (float *)(veh + VEH_WHEEL0) : NULL;
    BYTE *cm = camera_mgr();
    float *cp = cm ? (float *)(cm + CAM_WORLD_MATRIX + 0x30) : NULL;
    if (cp) LOG("%s campos %.2f %.2f %.2f", tag, cp[0], cp[1], cp[2]);
    LOG("%s vi=%d veh=%p body=%p | vehpos %.2f %.2f %.2f | bodypos %.2f %.2f %.2f | bodyvel %.2f %.2f %.2f | wheel0 %.2f %.2f %.2f",
        tag, vi, (void *)veh, (void *)body,
        vp ? vp[0] : 0, vp ? vp[1] : 0, vp ? vp[2] : 0,
        bp ? bp[0] : 0, bp ? bp[1] : 0, bp ? bp[2] : 0,
        bv ? bv[0] : 0, bv ? bv[1] : 0, bv ? bv[2] : 0,
        w0 ? w0[0] : 0, w0 ? w0[1] : 0, w0 ? w0[2] : 0);
}

void watch_start(const char *name, void *addr, DWORD ms);

void probe_frame(void) {
    if (key_pressed(VK_F10)) { BYTE *c = camera_mgr(); if (c) watch_start("camera pos", c + CAM_WORLD_MATRIX + 0x30, 2000); }
    if (key_pressed(VK_F11)) { BYTE *b = phys_body(player_vehicle_index()); if (b) watch_start("body pos", b + BODY_MATRIX + 0x30, 2000); }
    if (key_pressed(VK_F8)) probe_dump("F8");
    if (key_pressed(VK_F9)) {
        P->probe_logging = !P->probe_logging;
        LOG("probe logging %s", P->probe_logging ? "ON" : "OFF");
    }
    static DWORD last;
    if (P->probe_logging && GetTickCount() - last >= 250) {
        last = GetTickCount();
        probe_dump("tick");
    }
}
