// Diagnostics: F8 = one-off dump, F9 = toggle periodic logging of player car transforms.
#include "common.h"
#include "settings.h"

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
    if (S.key_debug && key_pressed(S.key_debug)) probe_dump("key");
    if (S.key_hud && key_pressed(S.key_hud)) { S.hide_hud = (S.hide_hud + 1) % 3; LOG("hide hud mode = %d", S.hide_hud); }
    static DWORD last;
    if (P->probe_logging && GetTickCount() - last >= 250) {
        last = GetTickCount();
        probe_dump("tick");
    }
}
