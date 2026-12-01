#pragma once

typedef struct Settings {
    // movement
    float fly_speed, fly_fast;
    float walk_speed, run_speed;
    float jump, gravity, eye_height;
    // look
    float mouse_sens;        // multiplier, 1.0 = default
    int invert_y;
    // hotkeys (virtual-key codes)
    int key_menu, key_fly, key_walk, key_debug;
} Settings;

extern Settings S;

void settings_defaults(Settings *s);
void settings_load(void);
void settings_save(void);
const char *key_name(int vk);   // human readable name for a virtual-key code
