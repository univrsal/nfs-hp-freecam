// Addresses and structures for NFS11.exe v1.0.5.0 (Steam, PE timestamp 1304508506).
// Engine is Y-up. Matrices are row-major 4x4, translation in row 3 (floats 12..14); float 15 is junk.
#pragma once
#include <windows.h>

#define NFS11_TIMESTAMP 1304508506u

// Import table slot for d3d9!Direct3DCreate9
#define IAT_Direct3DCreate9 0x00c3b4d8

// ---- game object (Lua bindings: TeleportVehicle @0x53e690, GetPlayerSpeedMPH @0x53f1b0)
#define G_GAME_PTR            0x00e2e66c
#define GAME_PLAYER_SLOT      0x5f04        // int: local player's competitor index, -1 if none
#define GAME_COMPETITOR_BASE  0x1100        // competitor[i] = game + 0x1100 + i*0x9c0
#define COMPETITOR_STRIDE     0x9c0
#define COMPETITOR_COUNT      8
#define COMP_VEHICLE_INDEX    0x8ac         // int: vehicle index (-1 none); also slot "in use" byte at +0x8fc

// ---- vehicle world (speed function @0x4f7c10)
#define G_VEHWORLD_PTR        0x00e25284    // [[this]+4] = vehicle world
#define VW_HANDLE_BY_INDEX    0x44170       // int[vehicleIndex] -> handle (-1 none)
#define VW_VEHICLE_TABLE      0x425a0       // ptr to {u32 ?, Vehicle* }[handle]
#define VEH_MATRIX            0x1c0         // candidate: 4x4 transform, translation at +0x1f0
#define VEH_SPEED_VEC         0x1b60
#define VEH_WHEEL0            0xe20         // 4 wheel blocks, stride 0x110 (contact pos at +0x0, centre at +0x60)
#define VEH_WHEEL_STRIDE      0x110

// ---- physics bodies (@0x449690)
#define G_PHYSMGR_PTR         0x00e25264    // [[this]+4]+0x2c7c = base index into body table
#define G_BODY_TABLE          0x00e1b47c
#define BODY_MATRIX           0x10          // 4x4 transform, translation at +0x40
#define BODY_LINVEL           0x50

static inline BYTE *game_ptr(void) { return *(BYTE **)G_GAME_PTR; }

static inline int player_vehicle_index(void) {
    BYTE *g = game_ptr();
    if (!g) return -1;
    int p = *(int *)(g + GAME_PLAYER_SLOT);
    if (p < 0 || p >= COMPETITOR_COUNT) return -1;
    return *(int *)(g + GAME_COMPETITOR_BASE + p * COMPETITOR_STRIDE + COMP_VEHICLE_INDEX);
}

static inline BYTE *vehicle_obj(int idx) {
    BYTE *vw = *(BYTE **)G_VEHWORLD_PTR;
    if (!vw || idx < 0) return NULL;
    vw = *(BYTE **)(vw + 4);
    if (!vw) return NULL;
    int h = *(int *)(vw + VW_HANDLE_BY_INDEX + idx * 4);
    if (h < 0) return NULL;
    BYTE *tab = *(BYTE **)(vw + VW_VEHICLE_TABLE);
    return tab ? *(BYTE **)(tab + h * 8 + 4) : NULL;
}

static inline BYTE *phys_body(int idx) {
    BYTE *pm = *(BYTE **)G_PHYSMGR_PTR;
    if (!pm || idx < 0) return NULL;
    BYTE *inner = *(BYTE **)(pm + 4);
    if (!inner) return NULL;
    int base = *(int *)(inner + 0x2c7c);
    return *(BYTE **)(G_BODY_TABLE + (base + idx) * 4);
}

// ---- camera manager (Lua GetCameraPosition @0x5470a0)
#define G_CAMMGR_PTR          0x00e25274    // [[this]+4] = camera manager
#define CAM_WORLD_MATRIX      0x110         // rows: right, up, forward, position(+0x140)
#define CAM_GAMEPLAY_CAMS     0x2d80        // ptr[8]; active index at +0x2db8; their matrix pos at +0x40

static inline BYTE *camera_mgr(void) {
    BYTE *c = *(BYTE **)G_CAMMGR_PTR;
    return c ? *(BYTE **)(c + 4) : NULL;
}
