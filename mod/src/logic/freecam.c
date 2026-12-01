// On-foot / free-fly player. Overrides the main camera by hooking View::SetWorldMatrix.
//   Fly / walk hotkeys come from settings (defaults F6 / F7); pressing the active mode's key returns to the car
//   Mouse look, WASD move, Shift run/fast, Space jump (walk) / up (fly), Ctrl down (fly)
#include "common.h"
#include "collision.h"
#include "settings.h"
#include <math.h>
#include <stdio.h>

// 0x4034a0: void __thiscall View::SetWorldMatrix(const Matrix44 *m): world -> this+0x100, inverse (view) -> this+0x0,
// then calls 0x83f220. The main camera's view object is camera_mgr()+0x10. Found with a write watchpoint.
#define FN_CAM_SET_MATRIX 0x004034a0
#define CAMMGR_VIEW_OFF   0x10

// walker tuning
#define W_RADIUS   0.35f
#define W_HEIGHT   1.80f
#define W_STEP     0.45f
#define W_MIN_NY   0.55f     // floor if normal.y >= this (~57 degrees)

typedef struct { float m[16]; } __attribute__((aligned(16))) Mat44;

void *o_cam_set_matrix;                       // trampoline (used by the asm stub)
static Mat44 g_override;

const float *__cdecl on_cam_set_matrix(BYTE *self, const float *m) {
    BYTE *cm = camera_mgr();
    if (P->mode != MODE_CAR && cm && self == cm + CAMMGR_VIEW_OFF) return g_override.m;
    return m;
}

__asm__(
    ".globl _det_cam_set_matrix\n"
    "_det_cam_set_matrix:\n"
    "    pushl %ecx\n"
    "    pushl 8(%esp)\n"
    "    pushl %ecx\n"
    "    call _on_cam_set_matrix\n"
    "    addl $8, %esp\n"
    "    popl %ecx\n"
    "    movl %eax, 4(%esp)\n"
    "    jmp *_o_cam_set_matrix\n");
void det_cam_set_matrix(void);

static double now_s(void) {
    static LARGE_INTEGER f; LARGE_INTEGER c;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart / (double)f.QuadPart;
}

static void build_matrix(const float *eye) {
    float cy = cosf(P->cam_yaw), sy = sinf(P->cam_yaw), cp = cosf(P->cam_pitch), sp = sinf(P->cam_pitch);
    float f[3] = { cp * sy, sp, cp * cy };
    float r[3] = { f[2], 0, -f[0] };
    float rl = sqrtf(r[0] * r[0] + r[2] * r[2]); if (rl < 1e-6f) rl = 1; r[0] /= rl; r[2] /= rl;
    float u[3] = { f[1] * r[2] - f[2] * r[1], f[2] * r[0] - f[0] * r[2], f[0] * r[1] - f[1] * r[0] };
    float *m = g_override.m;
    m[0] = r[0]; m[1] = r[1]; m[2] = r[2]; m[3] = 0;
    m[4] = u[0]; m[5] = u[1]; m[6] = u[2]; m[7] = 0;
    m[8] = f[0]; m[9] = f[1]; m[10] = f[2]; m[11] = 0;
    m[12] = eye[0]; m[13] = eye[1]; m[14] = eye[2]; m[15] = 1;
}

// ---------------------------------------------------------------- car hold

static BYTE *player_body(void) { return phys_body(player_vehicle_index()); }

static void car_save(void) {
    BYTE *b = player_body();
    if (!b) { P->car_saved = 0; return; }
    memcpy(P->car_matrix, b + BODY_MATRIX, 64);
    P->car_saved = 1;
}

static void car_hold(void) {
    BYTE *b = player_body();
    if (!b || !P->car_saved) return;
    float *m = (float *)(b + BODY_MATRIX);
    float dx = m[12] - P->car_matrix[12], dy = m[13] - P->car_matrix[13], dz = m[14] - P->car_matrix[14];
    if (dx * dx + dy * dy + dz * dz > 0.01f * 0.01f) memcpy(m, P->car_matrix, 64);
    memset(b + BODY_LINVEL, 0, 16);
}

// ---------------------------------------------------------------- walker physics

#define MAX_TRIS 8192
static Tri g_tris[MAX_TRIS];
static int g_ntris;

static float ground_below(float x, float ytop, float z, float maxDrop, int *found) {
    float qmn[3] = { x - 0.5f, ytop - maxDrop - 1, z - 0.5f }, qmx[3] = { x + 0.5f, ytop + 1, z + 0.5f };
    static Tri tmp[2048];
    int n = coll_gather(qmn, qmx, tmp, 2048);
    float best = -1e9f; *found = 0;
    for (int i = 0; i < n; i++) {
        if (tmp[i].n[1] < W_MIN_NY && tmp[i].n[1] > -W_MIN_NY) continue;   // floors (either winding)
        float y;
        if (vray_tri(x, z, ytop - maxDrop, ytop, &tmp[i], &y) && y > best) { best = y; *found = 1; }
    }
    return best;
}

static void push_out_sphere(float *feet, float cy, int isHead) {
    float c[3] = { feet[0], feet[1] + cy, feet[2] };
    for (int i = 0; i < g_ntris; i++) {
        const Tri *t = &g_tris[i];
        float ny = fabsf(t->n[1]);
        int ceiling = 0;
        if (ny >= W_MIN_NY) {               // floor/ceiling-like surface: floors are handled by the ground ray
            if (!isHead) continue;
            ceiling = 1;                    // head sphere treats it as a ceiling only if it is above the head centre
        }
        float q[3]; closest_point_on_tri(c, t, q);
        if (ceiling && q[1] < c[1]) continue;
        float d[3] = { c[0] - q[0], c[1] - q[1], c[2] - q[2] };
        float dist2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
        if (dist2 >= W_RADIUS * W_RADIUS) continue;
        float dist = sqrtf(dist2);
        if (dist < 1e-5f) continue;
        float pen = W_RADIUS - dist;
        if (ceiling) {                      // push down, stop upward motion
            feet[1] -= pen; c[1] -= pen;
            if (P->vy > 0) P->vy = 0;
            continue;
        }
        float hx = d[0], hz = d[2], hl = sqrtf(hx * hx + hz * hz);
        if (hl < 1e-4f) continue;
        hx /= hl; hz /= hl;
        feet[0] += hx * pen; feet[2] += hz * pen;
        c[0] = feet[0]; c[2] = feet[2];
    }
}

static void walk_step(float dt, float wx, float wz, int jump) {
    float *p = P->feet;
    float qmn[3] = { p[0] - 3, p[1] - 4, p[2] - 3 }, qmx[3] = { p[0] + 3, p[1] + W_HEIGHT + 2, p[2] + 3 };
    g_ntris = coll_gather(qmn, qmx, g_tris, MAX_TRIS);

    if (g_ntris == 0) {   // no collision here (not loaded / outside the world): hover in place rather than fall forever
        p[0] += wx * dt; p[2] += wz * dt; P->vy = 0;
        return;
    }

    // horizontal move, then resolve walls with three stacked spheres (several iterations)
    p[0] += wx * dt; p[2] += wz * dt;
    for (int it = 0; it < 3; it++) {
        push_out_sphere(p, W_STEP + W_RADIUS, 0);
        push_out_sphere(p, (W_STEP + W_HEIGHT) * 0.5f, 0);
        push_out_sphere(p, W_HEIGHT - W_RADIUS, 1);
    }

    // vertical
    if (jump && P->on_ground) { P->vy = S.jump; P->on_ground = 0; }
    P->vy -= S.gravity * dt;
    if (P->vy < -60) P->vy = -60;
    float ynew = p[1] + P->vy * dt;
    float drop = (p[1] - ynew) + (P->on_ground ? 0.35f : 0.0f);   // stick to slopes/steps when walking down
    if (drop < 0) drop = 0;
    int found;
    float g = ground_below(p[0], p[1] + W_STEP, p[2], W_STEP + drop + 0.01f, &found);
    if (found && P->vy <= 0) {
        p[1] = g; P->vy = 0; P->on_ground = 1;
    } else {
        p[1] = ynew; P->on_ground = 0;
    }
    if (p[1] < -200) {   // fell out of the world: put back on the highest ground here
        int f2; float g2 = ground_below(p[0], 2000, p[2], 2400, &f2);
        p[1] = f2 ? g2 : 50; P->vy = 0;
        LOG("fell out of world, reset to y=%.1f", p[1]);
    }
}

// ---------------------------------------------------------------- mode switching

static void cam_from_game(void) {
    BYTE *cm = camera_mgr();
    if (!cm) return;
    float *m = (float *)(cm + CAM_WORLD_MATRIX);
    P->cam_pos[0] = m[12]; P->cam_pos[1] = m[13]; P->cam_pos[2] = m[14];
    P->cam_yaw = atan2f(m[8], m[10]);
    P->cam_pitch = asinf(fmaxf(-1.f, fminf(1.f, m[9])));
}

int ui_is_open(void);

static void enter_mode(int mode) {
    int prev = P->mode;
    if (mode == prev) mode = MODE_CAR;
    if (prev == MODE_CAR && mode != MODE_CAR) { cam_from_game(); car_save(); }
    if (mode == MODE_WALK) {
        coll_refresh(1);
        if (prev == MODE_FLY) {
            P->feet[0] = P->cam_pos[0]; P->feet[1] = P->cam_pos[1] - S.eye_height; P->feet[2] = P->cam_pos[2];
        } else {
            BYTE *b = player_body();
            float *m = b ? (float *)(b + BODY_MATRIX) : NULL;
            if (m) {   // step out beside the car (along its local X axis)
                P->feet[0] = m[12] + m[0] * 2.2f; P->feet[1] = m[13] + 1.0f; P->feet[2] = m[14] + m[2] * 2.2f;
            } else {
                P->feet[0] = P->cam_pos[0]; P->feet[1] = P->cam_pos[1] - S.eye_height; P->feet[2] = P->cam_pos[2];
            }
        }
        int found;
        float g = ground_below(P->feet[0], P->feet[1] + 3.0f, P->feet[2], 60.0f, &found);
        if (found) P->feet[1] = g;
        P->vy = 0; P->on_ground = found;
        P->cam_pitch = 0;
    }
    if (mode == MODE_FLY && prev == MODE_WALK) {
        P->cam_pos[0] = P->feet[0]; P->cam_pos[1] = P->feet[1] + S.eye_height; P->cam_pos[2] = P->feet[2];
    }
    P->mode = mode;
    LOG("mode %d -> %d (collision lists loaded: %d)", prev, mode, coll_num_lists());
}

void player_set_mode(int mode) { if (mode != P->mode) enter_mode(mode); }

void player_status(char *buf, int n) {
    static const char *names[] = { "Driving", "Flying", "Walking" };
    const float *p = P->mode == MODE_WALK ? P->feet : P->cam_pos;
    if (P->mode == MODE_CAR) snprintf(buf, n, "Driving  |  collision areas loaded: %d", coll_num_lists());
    else snprintf(buf, n, "%s at %.0f %.0f %.0f  |  collision areas: %d", names[P->mode], p[0], p[1], p[2], coll_num_lists());
}

// ---------------------------------------------------------------- frame

int freecam_startup(void) {
    o_cam_set_matrix = H->hook((void *)FN_CAM_SET_MATRIX, 6, (void *)det_cam_set_matrix);
    if (!o_cam_set_matrix) { LOG("freecam: hook failed"); return 1; }
    if (P->mode < MODE_CAR || P->mode > MODE_WALK) P->mode = MODE_CAR;
    coll_refresh(1);
    LOG("collision lists loaded: %d", coll_num_lists());
    return 0;
}

static void mouse_look(void) {
    HWND w = H->hwnd();
    if (w && GetForegroundWindow() == w) {
        RECT rc; GetClientRect(w, &rc);
        POINT c = { (rc.right - rc.left) / 2, (rc.bottom - rc.top) / 2 };
        ClientToScreen(w, &c);
        POINT p; GetCursorPos(&p);
        if (P->mouse_primed) {
            float k = 0.0025f * S.mouse_sens;
            P->cam_yaw -= (p.x - c.x) * k;   // camera 'right' row is screen-left in this engine
            P->cam_pitch -= (p.y - c.y) * k * (S.invert_y ? -1.f : 1.f);
            if (P->cam_pitch > 1.55f) P->cam_pitch = 1.55f;
            if (P->cam_pitch < -1.55f) P->cam_pitch = -1.55f;
        }
        SetCursorPos(c.x, c.y);
        P->mouse_primed = 1;
    } else {
        P->mouse_primed = 0;
    }
}

void freecam_frame(void) {
    static double last;
    double t = now_s();
    float dt = last ? (float)(t - last) : 0; last = t;
    if (dt > 0.1f) dt = 0.1f;

    int menu = ui_is_open();
    if (!menu && S.key_fly && key_pressed(S.key_fly)) enter_mode(MODE_FLY);
    if (!menu && S.key_walk && key_pressed(S.key_walk)) enter_mode(MODE_WALK);
    if (P->mode == MODE_CAR) return;

    coll_refresh(0);
    car_hold();
    if (menu) {   // freeze the player while the menu has the mouse; keep the camera where it is
        if (P->mode == MODE_FLY) build_matrix(P->cam_pos);
        else { float eye[3] = { P->feet[0], P->feet[1] + S.eye_height, P->feet[2] }; build_matrix(eye); }
        P->mouse_primed = 0;
        return;
    }
    mouse_look();

    float fx = sinf(P->cam_yaw), fz = cosf(P->cam_yaw);
    float in_f = (key_down('W') ? 1.f : 0.f) - (key_down('S') ? 1.f : 0.f);
    float in_r = (key_down('A') ? 1.f : 0.f) - (key_down('D') ? 1.f : 0.f);   // A/D swapped by engine convention

    if (P->mode == MODE_FLY) {
        float speed = key_down(VK_SHIFT) ? S.fly_fast : S.fly_speed;
        float cp = cosf(P->cam_pitch), sp = sinf(P->cam_pitch);
        float mv[3] = { fx * cp * in_f + fz * in_r, sp * in_f, fz * cp * in_f - fx * in_r };
        if (key_down(VK_SPACE)) mv[1] += 1;
        if (key_down(VK_CONTROL)) mv[1] -= 1;
        for (int i = 0; i < 3; i++) P->cam_pos[i] += mv[i] * speed * dt;
        build_matrix(P->cam_pos);
    } else {
        float speed = key_down(VK_SHIFT) ? S.run_speed : S.walk_speed;
        float wx = fx * in_f + fz * in_r, wz = fz * in_f - fx * in_r;
        float l = sqrtf(wx * wx + wz * wz);
        if (l > 1) { wx /= l; wz /= l; }
        int jump = key_down(VK_SPACE);
        float rem = dt;   // fixed substeps for stable collision at low frame rates
        while (rem > 1e-5f) {
            float h = rem > 1.f / 120.f ? 1.f / 120.f : rem;
            walk_step(h, wx * speed, wz * speed, jump);
            jump = 0;
            rem -= h;
        }
        float eye[3] = { P->feet[0], P->feet[1] + S.eye_height, P->feet[2] };
        P->cam_pos[0] = eye[0]; P->cam_pos[1] = eye[1]; P->cam_pos[2] = eye[2];
        build_matrix(eye);
    }
}

void freecam_debug(void) {
    int found;
    float g = ground_below(P->feet[0], P->feet[1] + 2, P->feet[2], 50, &found);
    LOG("player mode %d feet %.2f %.2f %.2f vy %.2f ground %s %.2f lists %d tris %d",
        P->mode, P->feet[0], P->feet[1], P->feet[2], P->vy, found ? "yes" : "no", g, coll_num_lists(), g_ntris);
}

// remote test: "ground" -> ground height under the car and a few offsets
int cmd_extra(const char *line) {
    if (strncmp(line, "ground", 6) != 0) return 0;
    BYTE *b = player_body();
    if (!b) { LOG("ground: no body"); return 1; }
    float *m = (float *)(b + BODY_MATRIX);
    for (int k = -2; k <= 2; k++) {
        float x = m[12] + k * 3.0f, z = m[14];
        int found; float g = ground_below(x, m[13] + 5, z, 30, &found);
        float qmn[3] = { x - 3, m[13] - 4, z - 3 }, qmx[3] = { x + 3, m[13] + 4, z + 3 };
        int n = coll_gather(qmn, qmx, g_tris, MAX_TRIS);
        LOG("ground at %.1f,%.1f: %s %.2f (car y %.2f) tris-in-6m-box %d", x, z, found ? "hit" : "miss", g, m[13], n);
    }
    return 1;
}
