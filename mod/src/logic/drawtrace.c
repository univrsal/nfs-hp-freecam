// Diagnostics: record the call stacks of all D3D9 draw calls for one frame ("drawtrace" command).
// Used to find which game functions draw what (e.g. the HUD, drawn last before Present).
#define CINTERFACE
#include "common.h"
#include <d3d9.h>

int is_ret_addr(DWORD a);   // watch.c

#define MAX_DRAWS 4096
#define DEPTH 10
typedef struct { DWORD stack[DEPTH]; int type; UINT count; } DrawRec;
static DrawRec g_draws[MAX_DRAWS];
static volatile LONG g_ndraws;
static void **g_vt;
static void *g_orig[4];
static int g_state;   // 0 idle, 1 armed (patch at next frame), 2 recording

static void record(int type, UINT count) {
    LONG i = InterlockedIncrement(&g_ndraws) - 1;
    if (i >= MAX_DRAWS) return;
    DrawRec *r = &g_draws[i];
    r->type = type; r->count = count;
    int n = 0;
    DWORD *sp = (DWORD *)__builtin_frame_address(0);
    for (int k = 0; k < 2048 && n < DEPTH; k++)
        if (is_ret_addr(sp[k])) r->stack[n++] = sp[k];
    while (n < DEPTH) r->stack[n++] = 0;
}

typedef HRESULT (STDMETHODCALLTYPE *DP_t)(IDirect3DDevice9 *, D3DPRIMITIVETYPE, UINT, UINT);
typedef HRESULT (STDMETHODCALLTYPE *DIP_t)(IDirect3DDevice9 *, D3DPRIMITIVETYPE, INT, UINT, UINT, UINT, UINT);
typedef HRESULT (STDMETHODCALLTYPE *DPUP_t)(IDirect3DDevice9 *, D3DPRIMITIVETYPE, UINT, const void *, UINT);
typedef HRESULT (STDMETHODCALLTYPE *DIPUP_t)(IDirect3DDevice9 *, D3DPRIMITIVETYPE, UINT, UINT, UINT, const void *, D3DFORMAT, const void *, UINT);

static HRESULT STDMETHODCALLTYPE hk_DP(IDirect3DDevice9 *d, D3DPRIMITIVETYPE t, UINT s, UINT c) {
    record(0, c); return ((DP_t)g_orig[0])(d, t, s, c);
}
static HRESULT STDMETHODCALLTYPE hk_DIP(IDirect3DDevice9 *d, D3DPRIMITIVETYPE t, INT b, UINT mi, UINT nv, UINT si, UINT c) {
    record(1, c); return ((DIP_t)g_orig[1])(d, t, b, mi, nv, si, c);
}
static HRESULT STDMETHODCALLTYPE hk_DPUP(IDirect3DDevice9 *d, D3DPRIMITIVETYPE t, UINT c, const void *v, UINT st) {
    record(2, c); return ((DPUP_t)g_orig[2])(d, t, c, v, st);
}
static HRESULT STDMETHODCALLTYPE hk_DIPUP(IDirect3DDevice9 *d, D3DPRIMITIVETYPE t, UINT mi, UINT nv, UINT c, const void *i, D3DFORMAT f, const void *v, UINT st) {
    record(3, c); return ((DIPUP_t)g_orig[3])(d, t, mi, nv, c, i, f, v, st);
}

static void patch(int on) {
    static const int idx[4] = { 81, 82, 83, 84 };
    void *hooks[4] = { (void *)hk_DP, (void *)hk_DIP, (void *)hk_DPUP, (void *)hk_DIPUP };
    DWORD old;
    VirtualProtect(&g_vt[81], 4 * sizeof(void *), PAGE_READWRITE, &old);
    for (int i = 0; i < 4; i++) {
        if (on) { g_orig[i] = g_vt[idx[i]]; g_vt[idx[i]] = hooks[i]; }
        else g_vt[idx[i]] = g_orig[i];
    }
    VirtualProtect(&g_vt[81], 4 * sizeof(void *), old, &old);
}

void drawtrace_request(void) { if (g_state == 0) g_state = 1; }

// called at Present time (end of a frame)
void drawtrace_frame(void) {
    if (g_state == 1 && H->device) {
        g_vt = *(void ***)H->device;
        g_ndraws = 0;
        patch(1);
        g_state = 2;
        return;
    }
    if (g_state != 2) return;
    patch(0);
    g_state = 0;
    LONG n = g_ndraws > MAX_DRAWS ? MAX_DRAWS : g_ndraws;
    LOG("drawtrace: %ld draw calls in one frame; last 120 (newest last):", n);
    // collapse consecutive draws with identical stacks
    for (LONG i = n > 120 ? n - 120 : 0; i < n; i++) {
        DrawRec *r = &g_draws[i];
        int same = 1;
        LONG j = i + 1;
        while (j < n && !memcmp(g_draws[j].stack, r->stack, sizeof r->stack)) { same++; j++; }
        LOG("  #%ld x%d t%d n%u: %08lx %08lx %08lx %08lx %08lx %08lx %08lx %08lx %08lx %08lx", i, same, r->type, r->count,
            r->stack[0], r->stack[1], r->stack[2], r->stack[3], r->stack[4], r->stack[5], r->stack[6], r->stack[7], r->stack[8], r->stack[9]);
        i = j - 1;
    }
}

void drawtrace_shutdown(void) {
    if (g_state == 2) patch(0);
    g_state = 0;
}
