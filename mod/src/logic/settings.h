#pragma once

typedef struct Settings {
    // movement
    float fly_speed, fly_fast;
    float walk_speed, run_speed;
    float jump, gravity, eye_height;
    // look
    float mouse_sens;        // multiplier, 1.0 = default
    int invert_y;
    // display
    int hide_hud;            // HUD_HIDE_*
    // startup
    int skip_intro;          // skip intro movies, press start, autosave notice and Autolog login form
    // hotkeys (virtual-key codes)
    int key_menu, key_fly, key_walk, key_debug, key_hud;
} Settings;

enum { HUD_HIDE_NEVER = 0, HUD_HIDE_OUT_OF_CAR = 1, HUD_HIDE_ALWAYS = 2 };
extern Settings S;

void settings_defaults(Settings *s);
void settings_load(void);
void settings_save(void);
const char *key_name(int vk);   // human readable name for a virtual-key code
