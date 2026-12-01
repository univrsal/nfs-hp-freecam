// Remote commands: write lines to walkaround_cmd.txt in the game folder; the file is consumed (deleted).
//   watch cam | watch body | watch 0xADDR [ms]
//   dump
#include "common.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void watch_start(const char *name, void *addr, DWORD ms);
void probe_dump(const char *tag);
void drawtrace_request(void);
void shot_request(const char *name);
int hud_cmd(const char *a, const char *b);
int boot_cmd(const char *a, const char *b);
int ui_cmd(const char *a);
int cmd_extra(const char *line);   // optional hook for other modules (returns 1 if handled)

static char g_path[MAX_PATH];

static void init_path(void) {
    HMODULE self;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       (LPCSTR)init_path, &self);
    GetModuleFileNameA(self, g_path, MAX_PATH);
    char *s = strrchr(g_path, '\\');
    strcpy(s ? s + 1 : g_path, "walkaround_cmd.txt");
}

static void run(char *line) {
    char *nl = strpbrk(line, "\r\n"); if (nl) *nl = 0;
    if (!*line) return;
    LOG("cmd: %s", line);
    char a[64] = "", b[64] = "", c[64] = "";
    sscanf(line, "%63s %63s %63s", a, b, c);
    DWORD ms = c[0] ? strtoul(c, NULL, 0) : 2000;
    if (!strcmp(a, "watch")) {
        if (!strcmp(b, "cam")) { BYTE *m = camera_mgr(); if (m) watch_start("camera pos", m + CAM_WORLD_MATRIX + 0x30, ms); }
        else if (!strcmp(b, "body")) { BYTE *x = phys_body(player_vehicle_index()); if (x) watch_start("body pos", x + BODY_MATRIX + 0x30, ms); }
        else if (!strcmp(b, "wheel")) { BYTE *v = vehicle_obj(player_vehicle_index()); if (v) watch_start("wheel0 contact", v + VEH_WHEEL0, ms); }
        else watch_start(b, (void *)strtoul(b, NULL, 0), ms);
    } else if (!strcmp(a, "shot")) {
        shot_request(b);
    } else if (!strcmp(a, "hud")) {
        if (!hud_cmd(b, c)) LOG("cmd: bad hud subcommand");
    } else if (!strcmp(a, "ui")) {
        if (!ui_cmd(b)) LOG("cmd: bad ui subcommand");
    } else if (!strcmp(a, "hsm")) {
        if (!boot_cmd(b, c)) LOG("cmd: bad hsm subcommand");
    } else if (!strcmp(a, "drawtrace")) {
        drawtrace_request();
    } else if (!strcmp(a, "dump")) {
        probe_dump("cmd");
    } else if (!cmd_extra(line)) {
        LOG("cmd: unknown");
    }
}

void cmd_frame(void) {
    static DWORD last;
    if (GetTickCount() - last < 250) return;
    last = GetTickCount();
    if (!g_path[0]) init_path();
    FILE *f = fopen(g_path, "r");
    if (!f) return;
    char line[256];
    char lines[8][256]; int n = 0;
    while (n < 8 && fgets(line, sizeof line, f)) strcpy(lines[n++], line);
    fclose(f);
    DeleteFileA(g_path);
    for (int i = 0; i < n; i++) run(lines[i]);
}
