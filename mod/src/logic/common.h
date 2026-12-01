#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "../game.h"
#include "../host_api.h"

extern const HostApi *H;
#define LOG(...) H->log(__VA_ARGS__)

// State that survives hot reloads (lives in loader-owned memory).
#define PERSIST_MAGIC 0x57414C33u  // 'WAL1' — bump when the layout changes
typedef struct Persist {
    unsigned magic;
    unsigned reloads;
    int probe_logging;
    int mode;               // MODE_*
    int mouse_primed;
    float cam_pos[3];       // eye position (fly) / last eye (walk)
    float cam_yaw, cam_pitch;
    float feet[3];          // walker feet position
    float vy;
    int on_ground;
    int car_saved;
    float car_matrix[16];
} Persist;
enum { MODE_CAR = 0, MODE_FLY = 1, MODE_WALK = 2 };
extern Persist *P;

int key_pressed(int vk);   // rising edge, only while the game window has focus
int key_down(int vk);
