// In-game settings menu (Nuklear + D3D9), drawn from the Present hook.
#define CINTERFACE
#define COBJMACROS
#include "common.h"
#include <d3d9.h>
#include <stdio.h>
#include "nk_config.h"
#include "../../third_party/nuklear/nuklear_d3d9.h"
#include "settings.h"

void player_set_mode(int mode);
void player_status(char *buf, int n);

static struct nk_context *g_ctx;
static IDirect3DDevice9 *g_dev;
static UINT g_w, g_h;
static float g_scale = 1;
static int g_open;
static float g_mx, g_my;            // virtual cursor in back-buffer pixels
static int g_mousePrimed;
static int *g_capture;              // hotkey being rebound
static SHORT g_keyPrev[256];

int ui_is_open(void) { return g_open; }

static void ui_destroy(void) {
    if (g_ctx) { nk_d3d9_shutdown(); g_ctx = NULL; }
    g_dev = NULL;
}

static int backbuffer_size(IDirect3DDevice9 *dev, UINT *w, UINT *h) {
    IDirect3DSurface9 *bb;
    if (FAILED(IDirect3DDevice9_GetBackBuffer(dev, 0, 0, D3DBACKBUFFER_TYPE_MONO, &bb))) return 0;
    D3DSURFACE_DESC d; IDirect3DSurface9_GetDesc(bb, &d);
    IDirect3DSurface9_Release(bb);
    *w = d.Width; *h = d.Height;
    return 1;
}

static void ui_create(IDirect3DDevice9 *dev, UINT w, UINT h) {
    ui_destroy();
    g_dev = dev; g_w = w; g_h = h;
    g_scale = h / 1080.0f; if (g_scale < 1) g_scale = 1;
    g_ctx = nk_d3d9_init(dev, (int)w, (int)h);
    struct nk_font_atlas *atlas;
    nk_d3d9_font_stash_begin(&atlas);
    struct nk_font *font = nk_font_atlas_add_default(atlas, 14.0f * g_scale, NULL);
    nk_d3d9_font_stash_end();
    nk_style_set_font(g_ctx, &font->handle);
    nk_style_load_all_cursors(g_ctx, atlas->cursors);
    nk_style_show_cursor(g_ctx);
    // The default checkbox mark is darker than the box, so a ticked box looks empty. Use a light mark.
    g_ctx->style.checkbox.cursor_normal = nk_style_item_color(nk_rgb(210, 210, 210));
    g_ctx->style.checkbox.cursor_hover = nk_style_item_color(nk_rgb(255, 255, 255));
    g_mx = w * 0.5f; g_my = h * 0.5f;
    LOG("ui: created for %ux%u (scale %.2f)", w, h, g_scale);
}

// ---------------------------------------------------------------- input

static void poll_input(void) {
    HWND w = H->hwnd();
    int focused = w && GetForegroundWindow() == w;
    // relative mouse with re-centring: works even though the game captures the mouse with DirectInput
    if (focused) {
        RECT rc; GetClientRect(w, &rc);
        POINT c = { (rc.right - rc.left) / 2, (rc.bottom - rc.top) / 2 };
        ClientToScreen(w, &c);
        POINT p; GetCursorPos(&p);
        float sx = rc.right > 0 ? (float)g_w / rc.right : 1, sy = rc.bottom > 0 ? (float)g_h / rc.bottom : 1;
        if (g_mousePrimed) { g_mx += (p.x - c.x) * sx; g_my += (p.y - c.y) * sy; }
        SetCursorPos(c.x, c.y);
        g_mousePrimed = 1;
    } else {
        g_mousePrimed = 0;
    }
    g_mx = g_mx < 0 ? 0 : g_mx > g_w - 1 ? g_w - 1 : g_mx;
    g_my = g_my < 0 ? 0 : g_my > g_h - 1 ? g_h - 1 : g_my;

    int lmb = focused && (GetAsyncKeyState(VK_LBUTTON) & 0x8000);
    nk_input_begin(g_ctx);
    nk_input_motion(g_ctx, (int)g_mx, (int)g_my);
    nk_input_button(g_ctx, NK_BUTTON_LEFT, (int)g_mx, (int)g_my, lmb);
    nk_input_end(g_ctx);

    // hotkey capture: first newly pressed key (Escape cancels)
    for (int vk = 8; vk < 256; vk++) {
        SHORT s = GetAsyncKeyState(vk);
        int down = (s & 0x8000) != 0, was = (g_keyPrev[vk] & 0x8000) != 0;
        g_keyPrev[vk] = s;
        if (!g_capture || !focused || !down || was) continue;
        if (vk == VK_SHIFT || vk == VK_CONTROL || vk == VK_MENU || vk == VK_LBUTTON || vk == VK_RBUTTON || vk == VK_MBUTTON) continue;
        if (vk != VK_ESCAPE) *g_capture = vk;
        g_capture = NULL;
    }
}

// ---------------------------------------------------------------- layout

static void hotkey_row(const char *label, int *key) {
    nk_layout_row_dynamic(g_ctx, 26 * g_scale, 2);
    nk_label(g_ctx, label, NK_TEXT_LEFT);
    if (g_capture == key) {
        nk_button_label(g_ctx, "press a key... (Esc)");
    } else if (nk_button_label(g_ctx, key_name(*key))) {
        g_capture = key;
        for (int vk = 0; vk < 256; vk++) g_keyPrev[vk] = GetAsyncKeyState(vk);   // ignore keys already held
    }
}

static void prop(const char *name, float mn, float *v, float mx, float step) {
    nk_layout_row_dynamic(g_ctx, 26 * g_scale, 1);
    nk_property_float(g_ctx, name, mn, v, mx, step, step * 0.2f);
}

static void build(void) {
    struct nk_context *ctx = g_ctx;
    float W = 460 * g_scale, Hh = 720 * g_scale;
    if (!nk_begin(ctx, "Walkaround", nk_rect(40 * g_scale, 40 * g_scale, W, Hh),
                  NK_WINDOW_BORDER | NK_WINDOW_MOVABLE | NK_WINDOW_TITLE | NK_WINDOW_SCALABLE)) {
        nk_end(ctx);
        return;
    }
    char status[160];
    player_status(status, sizeof status);
    nk_layout_row_dynamic(ctx, 22 * g_scale, 1);
    nk_label(ctx, status, NK_TEXT_LEFT);

    nk_layout_row_dynamic(ctx, 30 * g_scale, 3);
    if (nk_button_label(ctx, "Drive")) player_set_mode(MODE_CAR);
    if (nk_button_label(ctx, "Fly")) player_set_mode(MODE_FLY);
    if (nk_button_label(ctx, "Walk")) player_set_mode(MODE_WALK);

    if (nk_tree_push(ctx, NK_TREE_TAB, "Movement", NK_MAXIMIZED)) {
        prop("#Fly speed (m/s)", 0.5f, &S.fly_speed, 200, 0.5f);
        prop("#Fly fast (m/s)", 1, &S.fly_fast, 1000, 1);
        prop("#Walk speed (m/s)", 0.5f, &S.walk_speed, 50, 0.1f);
        prop("#Run speed (m/s)", 0.5f, &S.run_speed, 100, 0.1f);
        prop("#Jump (m/s)", 0, &S.jump, 50, 0.1f);
        prop("#Gravity (m/s2)", 0, &S.gravity, 100, 0.5f);
        prop("#Eye height (m)", 0.2f, &S.eye_height, 5, 0.05f);
        nk_tree_pop(ctx);
    }
    if (nk_tree_push(ctx, NK_TREE_TAB, "Look", NK_MAXIMIZED)) {
        prop("#Mouse sensitivity", 0.05f, &S.mouse_sens, 10, 0.05f);
        nk_layout_row_dynamic(ctx, 26 * g_scale, 1);
        nk_bool inv = S.invert_y != 0;
        nk_checkbox_label(ctx, "Invert Y", &inv);
        S.invert_y = inv ? 1 : 0;
        nk_tree_pop(ctx);
    }
    if (nk_tree_push(ctx, NK_TREE_TAB, "Display", NK_MAXIMIZED)) {
        static const char *opts[] = { "Never", "On foot / flying", "Always" };
        nk_layout_row_dynamic(ctx, 26 * g_scale, 2);
        nk_label(ctx, "Hide game HUD", NK_TEXT_LEFT);
        if (S.hide_hud < 0 || S.hide_hud > 2) S.hide_hud = HUD_HIDE_OUT_OF_CAR;
        S.hide_hud = nk_combo(ctx, opts, 3, S.hide_hud, (int)(26 * g_scale), nk_vec2(220 * g_scale, 120 * g_scale));
        nk_layout_row_dynamic(ctx, 22 * g_scale, 1);
        nk_label(ctx, "(the game's own menus are hidden too)", NK_TEXT_LEFT);
        nk_bool skip = S.skip_intro != 0;
        nk_checkbox_label(ctx, "Skip intro and Autolog login (next start)", &skip);
        S.skip_intro = skip ? 1 : 0;
        nk_tree_pop(ctx);
    }
    if (nk_tree_push(ctx, NK_TREE_TAB, "Hotkeys", NK_MAXIMIZED)) {
        hotkey_row("Menu", &S.key_menu);
        hotkey_row("Fly", &S.key_fly);
        hotkey_row("Walk", &S.key_walk);
        hotkey_row("Toggle HUD", &S.key_hud);
        hotkey_row("Debug log", &S.key_debug);
        nk_tree_pop(ctx);
    }
    nk_layout_row_dynamic(ctx, 30 * g_scale, 2);
    if (nk_button_label(ctx, "Save")) settings_save();
    if (nk_button_label(ctx, "Defaults")) settings_defaults(&S);
    nk_end(ctx);
}

// ---------------------------------------------------------------- render

static void render(IDirect3DDevice9 *dev) {
    IDirect3DStateBlock9 *sb = NULL;
    if (FAILED(IDirect3DDevice9_CreateStateBlock(dev, D3DSBT_ALL, &sb))) return;
    IDirect3DSurface9 *oldRt = NULL, *oldDs = NULL, *bb = NULL;
    IDirect3DDevice9_GetRenderTarget(dev, 0, &oldRt);
    IDirect3DDevice9_GetDepthStencilSurface(dev, &oldDs);
    if (SUCCEEDED(IDirect3DDevice9_GetBackBuffer(dev, 0, 0, D3DBACKBUFFER_TYPE_MONO, &bb))) {
        IDirect3DDevice9_SetRenderTarget(dev, 0, bb);
        IDirect3DDevice9_SetDepthStencilSurface(dev, NULL);
        IDirect3DDevice9_SetVertexShader(dev, NULL);
        IDirect3DDevice9_SetPixelShader(dev, NULL);
        D3DMATRIX id = {{{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1}}};
        IDirect3DDevice9_SetTransform(dev, D3DTS_WORLD, &id);
        IDirect3DDevice9_SetTransform(dev, D3DTS_VIEW, &id);
        IDirect3DDevice9_SetRenderState(dev, D3DRS_FOGENABLE, FALSE);
        IDirect3DDevice9_SetRenderState(dev, D3DRS_ALPHATESTENABLE, FALSE);
        IDirect3DDevice9_SetRenderState(dev, D3DRS_STENCILENABLE, FALSE);
        IDirect3DDevice9_SetRenderState(dev, D3DRS_SRGBWRITEENABLE, FALSE);
        IDirect3DDevice9_SetRenderState(dev, D3DRS_COLORWRITEENABLE, 0xF);
        IDirect3DDevice9_SetRenderState(dev, D3DRS_SEPARATEALPHABLENDENABLE, FALSE);
        IDirect3DDevice9_SetTextureStageState(dev, 1, D3DTSS_COLOROP, D3DTOP_DISABLE);
        IDirect3DDevice9_SetTextureStageState(dev, 1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
        IDirect3DDevice9_SetSamplerState(dev, 0, D3DSAMP_SRGBTEXTURE, FALSE);
        IDirect3DDevice9_BeginScene(dev);
        nk_d3d9_render(NK_ANTI_ALIASING_ON);
        IDirect3DDevice9_EndScene(dev);
        IDirect3DSurface9_Release(bb);
    }
    IDirect3DDevice9_SetRenderTarget(dev, 0, oldRt);
    IDirect3DDevice9_SetDepthStencilSurface(dev, oldDs);
    if (oldRt) IDirect3DSurface9_Release(oldRt);
    if (oldDs) IDirect3DSurface9_Release(oldDs);
    IDirect3DStateBlock9_Apply(sb);
    IDirect3DStateBlock9_Release(sb);
}

// Log device state the game leaves bound at Present that fixed-function drawing depends on.
static void log_states(IDirect3DDevice9 *dev) {
    static const struct { D3DRENDERSTATETYPE s; const char *n; } rs[] = {
        { D3DRS_FILLMODE, "FILLMODE" }, { D3DRS_CLIPPING, "CLIPPING" }, { D3DRS_CLIPPLANEENABLE, "CLIPPLANEENABLE" },
        { D3DRS_WRAP0, "WRAP0" }, { D3DRS_ALPHATESTENABLE, "ALPHATEST" }, { D3DRS_STENCILENABLE, "STENCIL" },
        { D3DRS_COLORWRITEENABLE, "COLORWRITE" }, { D3DRS_SRGBWRITEENABLE, "SRGBWRITE" },
        { D3DRS_MULTISAMPLEANTIALIAS, "MSAA" }, { D3DRS_MULTISAMPLEMASK, "MSAAMASK" },
        { D3DRS_POINTSPRITEENABLE, "POINTSPRITE" }, { D3DRS_VERTEXBLEND, "VERTEXBLEND" },
        { D3DRS_INDEXEDVERTEXBLENDENABLE, "IDXVBLEND" }, { D3DRS_SHADEMODE, "SHADEMODE" },
        { D3DRS_SEPARATEALPHABLENDENABLE, "SEPALPHA" }, { D3DRS_ANTIALIASEDLINEENABLE, "AALINE" },
        { D3DRS_TWOSIDEDSTENCILMODE, "TWOSIDEDSTENCIL" }, { D3DRS_SCISSORTESTENABLE, "SCISSOR" },
    };
    char line[1024];
    int n = 0;
    for (unsigned i = 0; i < sizeof rs / sizeof rs[0]; i++) {
        DWORD v = 0;
        IDirect3DDevice9_GetRenderState(dev, rs[i].s, &v);
        n += snprintf(line + n, sizeof line - n, "%s=%lx ", rs[i].n, v);
    }
    extern unsigned nk_d3d9_last_vertices;
    LOG("ui states: last UI frame had %u vertices", nk_d3d9_last_vertices);
    LOG("ui states: %s", line);
    UINT freq = 0, off = 0, stride = 0;
    IDirect3DVertexBuffer9 *vb = NULL;
    IDirect3DDevice9_GetStreamSourceFreq(dev, 0, &freq);
    IDirect3DDevice9_GetStreamSource(dev, 0, &vb, &off, &stride);
    if (vb) IDirect3DVertexBuffer9_Release(vb);
    DWORD tci = 0, ttf = 0, mip = 0, lod = 0, maxmip = 0, aw = 0;
    IDirect3DDevice9_GetTextureStageState(dev, 0, D3DTSS_TEXCOORDINDEX, &tci);
    IDirect3DDevice9_GetTextureStageState(dev, 0, D3DTSS_TEXTURETRANSFORMFLAGS, &ttf);
    IDirect3DDevice9_GetSamplerState(dev, 0, D3DSAMP_MIPFILTER, &mip);
    IDirect3DDevice9_GetSamplerState(dev, 0, D3DSAMP_MIPMAPLODBIAS, &lod);
    IDirect3DDevice9_GetSamplerState(dev, 0, D3DSAMP_MAXMIPLEVEL, &maxmip);
    IDirect3DDevice9_GetSamplerState(dev, 0, D3DSAMP_ADDRESSW, &aw);
    LOG("ui states: stream0 freq=%x vb=%p off=%u stride=%u | tss0 texcoordindex=%lx ttf=%lx | samp0 mip=%lx lodbias=%lx maxmip=%lx addrw=%lx",
        freq, (void *)vb, off, stride, tci, ttf, mip, lod, maxmip, aw);
}

// "ui open" (toggle the menu) | "ui states" (log leftover device state)
int ui_cmd(const char *a) {
    if (!strcmp(a, "open")) { g_open = !g_open; g_capture = NULL; LOG("menu %s (cmd)", g_open ? "open" : "closed"); return 1; }
    if (!strcmp(a, "states")) { if (H->device) log_states((IDirect3DDevice9 *)H->device); return 1; }
    return 0;
}

// ---------------------------------------------------------------- public

void ui_frame(void) {
    if (key_pressed(S.key_menu)) {
        g_open = !g_open;
        g_capture = NULL;
        if (!g_open) settings_save();
        LOG("menu %s", g_open ? "open" : "closed");
    }
    if (!g_open) return;
    IDirect3DDevice9 *dev = (IDirect3DDevice9 *)H->device;
    if (!dev) return;
    UINT w, h;
    if (!backbuffer_size(dev, &w, &h)) return;
    if (!g_ctx || dev != g_dev || w != g_w || h != g_h) ui_create(dev, w, h);
    poll_input();
    build();
    render(dev);
}

void ui_shutdown(void) { ui_destroy(); }
