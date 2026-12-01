// Diagnostics: "shot [name]" command writes a downscaled screenshot of the back buffer (before our UI) as BMP.
#define CINTERFACE
#include "common.h"
#include <d3d9.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SHOT_W 960
#define SHOT_H 540

static char g_req[64];

void shot_request(const char *name) {
    snprintf(g_req, sizeof g_req, "%s", name && *name ? name : "shot");
}

static void write_bmp(const char *path, const BYTE *bits, int pitch) {
    FILE *f = fopen(path, "wb");
    if (!f) return;
    int row = SHOT_W * 3, pad = (4 - row % 4) % 4, size = (row + pad) * SHOT_H;
    BITMAPFILEHEADER fh = { 0x4D42, (DWORD)(sizeof fh + sizeof(BITMAPINFOHEADER) + size), 0, 0, sizeof fh + sizeof(BITMAPINFOHEADER) };
    BITMAPINFOHEADER ih = { sizeof ih, SHOT_W, SHOT_H, 1, 24, BI_RGB, (DWORD)size, 2835, 2835, 0, 0 };
    fwrite(&fh, sizeof fh, 1, f); fwrite(&ih, sizeof ih, 1, f);
    BYTE line[SHOT_W * 3 + 4] = {0};
    for (int y = SHOT_H - 1; y >= 0; y--) {
        const DWORD *src = (const DWORD *)(bits + y * pitch);
        for (int x = 0; x < SHOT_W; x++) { DWORD p = src[x]; line[x*3] = p & 0xFF; line[x*3+1] = (p >> 8) & 0xFF; line[x*3+2] = (p >> 16) & 0xFF; }
        fwrite(line, row + pad, 1, f);
    }
    fclose(f);
}

// late = called after our UI was drawn; requests named "ui:<name>" are captured there.
void shot_frame(int late) {
    if (!g_req[0] || !H->device || late != !strncmp(g_req, "ui:", 3)) return;
    RECT crop = { 0, 0, SHOT_W, SHOT_H }, *src = NULL;   // "ui:" shots: 1:1 crop from the top left ("@y" = offset)
    if (late) {
        memmove(g_req, g_req + 3, strlen(g_req + 3) + 1);
        char *at = strchr(g_req, '@');
        if (at) { *at = 0; crop.top = atoi(at + 1); crop.bottom = crop.top + SHOT_H; }
        src = &crop;
    }
    IDirect3DDevice9 *dev = (IDirect3DDevice9 *)H->device;
    IDirect3DSurface9 *bb = NULL, *rt = NULL, *sys = NULL;
    char path[MAX_PATH];
    if (FAILED(IDirect3DDevice9_GetBackBuffer(dev, 0, 0, D3DBACKBUFFER_TYPE_MONO, &bb))) goto done;
    if (FAILED(IDirect3DDevice9_CreateRenderTarget(dev, SHOT_W, SHOT_H, D3DFMT_X8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &rt, NULL))) goto done;
    if (FAILED(IDirect3DDevice9_StretchRect(dev, bb, src, rt, NULL, D3DTEXF_LINEAR))) { LOG("shot: StretchRect failed"); goto done; }
    if (FAILED(IDirect3DDevice9_CreateOffscreenPlainSurface(dev, SHOT_W, SHOT_H, D3DFMT_X8R8G8B8, D3DPOOL_SYSTEMMEM, &sys, NULL))) goto done;
    if (FAILED(IDirect3DDevice9_GetRenderTargetData(dev, rt, sys))) { LOG("shot: GetRenderTargetData failed"); goto done; }
    D3DLOCKED_RECT lr;
    if (SUCCEEDED(IDirect3DSurface9_LockRect(sys, &lr, NULL, D3DLOCK_READONLY))) {
        HMODULE self;
        GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)shot_frame, &self);
        GetModuleFileNameA(self, path, MAX_PATH);
        char *sl = strrchr(path, '\\');
        snprintf(sl ? sl + 1 : path, MAX_PATH - (sl ? (sl + 1 - path) : 0), "walkaround_%s.bmp", g_req);
        write_bmp(path, (const BYTE *)lr.pBits, lr.Pitch);
        IDirect3DSurface9_UnlockRect(sys);
        LOG("shot: wrote %s", path);
    }
done:
    if (sys) IDirect3DSurface9_Release(sys);
    if (rt) IDirect3DSurface9_Release(rt);
    if (bb) IDirect3DSurface9_Release(bb);
    g_req[0] = 0;
}
