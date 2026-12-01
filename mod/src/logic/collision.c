// World collision access: finds loaded PolygonSoupList resources in the "OWPhysics" heap and decodes
// nearby triangles. Every pointer is bounds-checked against the heap, so data being streamed out
// concurrently can at worst produce garbage triangles, never an access violation.
//
// HP2010 layouts (32-bit), see burnout.wiki "Polygon Soup List/Need for Speed" + own verification:
//   PolygonSoupList (0x30): Vec4 min, Vec4 max, PolygonSoup **soups, AABB4 *boxes, int numSoups, int dataSize
//   AABB4 (0x70, 4 boxes SoA): minX[4] minY[4] minZ[4] maxX[4] maxY[4] maxZ[4] mask[4]
//   PolygonSoup (0x10): Poly *polys, Vertex *verts (= soup+0x10), u16 size, s8 offX,offY,offZ, u8 numQuads, u8 numPolys, u8 numVerts
//   Vertex: u16 x,y,z  -> world = off*500 + v*(1000/65536)
//   Poly (0xC): u32 collisionTag, u8 idx[4], u8 edgeCos[4]; quads first (strip order: outline 0-1-3-2), triangles have idx[3]=0xFF
#include "common.h"
#include "collision.h"

#define G_OWPHYS_HEAP_LO 0x00e4a438
#define G_OWPHYS_HEAP_HI 0x00e4a43c
#define VSCALE (1000.0f / 65536.0f)
#define OSCALE 500.0f

#define MAX_LISTS 64
typedef struct { DWORD addr; float mn[3], mx[3]; } ListRef;
static ListRef g_lists[MAX_LISTS];
static int g_nlists;
static DWORD g_lo, g_hi;
static DWORD g_lastScan;

static inline int in_heap(DWORD p, DWORD len) { return p >= g_lo && p + len <= g_hi && p + len >= p; }

static int valid_list(DWORD a, ListRef *out) {
    const float *f = (const float *)a;
    const DWORD *u = (const DWORD *)a;
    for (int i = 0; i < 3; i++) {
        float mn = f[i], mx = f[4 + i];
        if (!(mn < mx) || mn < -15000 || mx > 15000 || mx - mn > 5000) return 0;
    }
    DWORD soups = u[8], boxes = u[9]; int ns = (int)u[10], ds = (int)u[11];
    if (ns <= 0 || ns > 5000 || ds <= 0x30 || ds > 0x1000000) return 0;
    if (!in_heap(soups, ns * 4) || !in_heap(boxes, ((ns + 3) / 4) * 0x70)) return 0;
    DWORD s0 = *(DWORD *)soups;
    if (!in_heap(s0, 0x10)) return 0;
    const BYTE *sp = (const BYTE *)s0;
    if (*(DWORD *)(sp + 4) != s0 + 0x10 || sp[14] == 0 || sp[13] > sp[14]) return 0;
    out->addr = a;
    for (int i = 0; i < 3; i++) { out->mn[i] = f[i]; out->mx[i] = f[4 + i]; }
    return 1;
}

void coll_refresh(int force) {
    if (!force && GetTickCount() - g_lastScan < 500) return;
    g_lastScan = GetTickCount();
    g_lo = *(DWORD *)G_OWPHYS_HEAP_LO;
    g_hi = *(DWORD *)G_OWPHYS_HEAP_HI;
    g_nlists = 0;
    if (!g_lo || g_hi <= g_lo || g_hi - g_lo > 0x10000000) return;
    for (DWORD a = (g_lo + 15) & ~15u; a + 0x30 <= g_hi && g_nlists < MAX_LISTS; a += 16) {
        if (valid_list(a, &g_lists[g_nlists])) {
            g_nlists++;
            a += 0x20;  // skip past this header
        }
    }
}

int coll_num_lists(void) { return g_nlists; }

static inline int box_overlap(const float *amn, const float *amx, const float *bmn, const float *bmx) {
    return amn[0] <= bmx[0] && amx[0] >= bmn[0] && amn[1] <= bmx[1] && amx[1] >= bmn[1] && amn[2] <= bmx[2] && amx[2] >= bmn[2];
}

static void emit(Tri *t, const float *a, const float *b, const float *c, DWORD tag) {
    for (int i = 0; i < 3; i++) { t->a[i] = a[i]; t->b[i] = b[i]; t->c[i] = c[i]; }
    float e1[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] }, e2[3] = { c[0] - a[0], c[1] - a[1], c[2] - a[2] };
    float n[3] = { e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0] };
    float l = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    if (l < 1e-8f) l = 1;
    for (int i = 0; i < 3; i++) t->n[i] = n[i] / l;
    t->tag = tag;
}

int coll_gather(const float qmn[3], const float qmx[3], Tri *out, int max) {
    int n = 0;
    for (int li = 0; li < g_nlists; li++) {
        ListRef *L = &g_lists[li];
        if (!box_overlap(qmn, qmx, L->mn, L->mx)) continue;
        const DWORD *u = (const DWORD *)L->addr;
        DWORD soups = u[8], boxes = u[9]; int ns = (int)u[10];
        if (ns <= 0 || ns > 5000 || !in_heap(soups, ns * 4) || !in_heap(boxes, ((ns + 3) / 4) * 0x70)) continue;
        for (int si = 0; si < ns; si++) {
            const float *B = (const float *)(boxes + (si >> 2) * 0x70);
            int k = si & 3;
            float bmn[3] = { B[0 + k], B[4 + k], B[8 + k] }, bmx[3] = { B[12 + k], B[16 + k], B[20 + k] };
            if (!box_overlap(qmn, qmx, bmn, bmx)) continue;
            DWORD sp = ((const DWORD *)soups)[si];
            if (!in_heap(sp, 0x10)) continue;
            const BYTE *s = (const BYTE *)sp;
            DWORD polys = *(const DWORD *)s, verts = *(const DWORD *)(s + 4);
            int nq = s[13], np = s[14], nv = s[15];
            if (nq > np || !in_heap(polys, np * 12) || !in_heap(verts, nv * 6)) continue;
            float off[3] = { (signed char)s[10] * OSCALE, (signed char)s[11] * OSCALE, (signed char)s[12] * OSCALE };
            const unsigned short *V = (const unsigned short *)verts;
            const BYTE *P = (const BYTE *)polys;
            for (int pi = 0; pi < np; pi++) {
                const BYTE *p = P + pi * 12;
                DWORD tag = *(const DWORD *)p;
                const BYTE *ix = p + 4;
                int cnt = pi < nq ? 4 : 3;
                float v[4][3];
                int bad = 0;
                for (int j = 0; j < cnt; j++) {
                    if (ix[j] >= nv) { bad = 1; break; }
                    for (int c = 0; c < 3; c++) v[j][c] = off[c] + V[ix[j] * 3 + c] * VSCALE;
                }
                if (bad) continue;
                if (n < max) emit(&out[n++], v[0], v[1], v[2], tag);
                if (cnt == 4 && n < max) emit(&out[n++], v[1], v[3], v[2], tag);
            }
        }
    }
    return n;
}

// ---------------------------------------------------------------- geometry helpers

void closest_point_on_tri(const float *p, const Tri *t, float *out) {
    const float *a = t->a, *b = t->b, *c = t->c;
    float ab[3], ac[3], ap[3];
    for (int i = 0; i < 3; i++) { ab[i] = b[i] - a[i]; ac[i] = c[i] - a[i]; ap[i] = p[i] - a[i]; }
#define DOT(x, y) ((x)[0] * (y)[0] + (x)[1] * (y)[1] + (x)[2] * (y)[2])
    float d1 = DOT(ab, ap), d2 = DOT(ac, ap);
    if (d1 <= 0 && d2 <= 0) { for (int i = 0; i < 3; i++) out[i] = a[i]; return; }
    float bp[3]; for (int i = 0; i < 3; i++) bp[i] = p[i] - b[i];
    float d3 = DOT(ab, bp), d4 = DOT(ac, bp);
    if (d3 >= 0 && d4 <= d3) { for (int i = 0; i < 3; i++) out[i] = b[i]; return; }
    float vc = d1 * d4 - d3 * d2;
    if (vc <= 0 && d1 >= 0 && d3 <= 0) { float v = d1 / (d1 - d3); for (int i = 0; i < 3; i++) out[i] = a[i] + v * ab[i]; return; }
    float cp[3]; for (int i = 0; i < 3; i++) cp[i] = p[i] - c[i];
    float d5 = DOT(ab, cp), d6 = DOT(ac, cp);
    if (d6 >= 0 && d5 <= d6) { for (int i = 0; i < 3; i++) out[i] = c[i]; return; }
    float vb = d5 * d2 - d1 * d6;
    if (vb <= 0 && d2 >= 0 && d6 <= 0) { float w = d2 / (d2 - d6); for (int i = 0; i < 3; i++) out[i] = a[i] + w * ac[i]; return; }
    float va = d3 * d6 - d5 * d4;
    if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0) {
        float w = (d4 - d3) / ((d4 - d3) + (d5 - d6));
        for (int i = 0; i < 3; i++) out[i] = b[i] + w * (c[i] - b[i]);
        return;
    }
    float denom = 1.0f / (va + vb + vc), v = vb * denom, w = vc * denom;
    for (int i = 0; i < 3; i++) out[i] = a[i] + ab[i] * v + ac[i] * w;
#undef DOT
}

// vertical ray: returns 1 and the hit height if the line x=px,z=pz crosses the triangle at y in [ylo, yhi]
int vray_tri(float px, float pz, float ylo, float yhi, const Tri *t, float *yhit) {
    float x0 = t->a[0], z0 = t->a[2], x1 = t->b[0], z1 = t->b[2], x2 = t->c[0], z2 = t->c[2];
    float det = (z1 - z2) * (x0 - x2) + (x2 - x1) * (z0 - z2);
    if (fabsf(det) < 1e-9f) return 0;
    float l0 = ((z1 - z2) * (px - x2) + (x2 - x1) * (pz - z2)) / det;
    float l1 = ((z2 - z0) * (px - x2) + (x0 - x2) * (pz - z2)) / det;
    float l2 = 1 - l0 - l1;
    if (l0 < -1e-4f || l1 < -1e-4f || l2 < -1e-4f) return 0;
    float y = l0 * t->a[1] + l1 * t->b[1] + l2 * t->c[1];
    if (y < ylo || y > yhi) return 0;
    *yhit = y;
    return 1;
}
