#include "keymap.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL3/SDL_keyboard.h>

#include "util/log.h"

#define MAX_KEYS 8 // the server handles 10 pointers
#define JOY_ID 100
#define AIM_ID 99
#define MOUSE_LEFT 0x7fff0001
#define MOUSE_RIGHT 0x7fff0003

static struct {
    bool loaded, enabled, has_joy, joy_down;
    float jx, jy, jr; // position 0..1, radius as a fraction of height
    bool dir[4];      // W A S D
    int count;
    bool has_aim, aim_down;
    float ax, ay, sens, cx, cy;
    SDL_Window *win; // non-NULL while the mouse is captured for aiming
    struct { SDL_Keycode key; float x, y; bool down; } keys[MAX_KEYS];
} km;

static bool
in_unit(float v) {
    return v >= 0 && v <= 1;
}

static SDL_Keycode
key_from_name(const char *name) {
    if (!strcmp(name, "MouseLeft")) {
        return MOUSE_LEFT;
    }
    if (!strcmp(name, "MouseRight")) {
        return MOUSE_RIGHT;
    }
    return SDL_GetKeyFromName(name);
}

// The sensitivity chosen in game is kept in "<profile>.sens"
static void
sens_file(FILE **f, const char *mode) {
    char path[1024];
    const char *profile = getenv("ANDARMAPPER_PROFILE");
    int n = profile ? snprintf(path, sizeof(path), "%s.sens", profile) : -1;
    *f = n > 0 && n < (int) sizeof(path) ? fopen(path, mode) : NULL;
}

static void
change_sens(float delta) {
    km.sens = SDL_clamp(km.sens + delta, 0.1f, 10.f);
    LOGI("Aim sensitivity: %.1f", km.sens);
    FILE *f;
    sens_file(&f, "w");
    if (f) {
        fprintf(f, "%.1f\n", km.sens);
        fclose(f);
    } else {
        LOGW("Could not save sensitivity");
    }
}

static void
load(void) {
    km.loaded = true;
    const char *path = getenv("ANDARMAPPER_PROFILE");
    if (!path) {
        return;
    }
    FILE *f = fopen(path, "r");
    if (!f) {
        LOGW("Cannot open profile: %s", path);
        return;
    }
    char line[128];
    while (fgets(line, sizeof(line), f)) {
        char name[32];
        float x, y, r;
        if (line[0] == '#' || line[0] == '\n' || line[0] == '\r') {
            continue;
        }
        if (sscanf(line, "joystick %f %f %f", &x, &y, &r) == 3
                && in_unit(x) && in_unit(y) && r > 0 && r <= 0.5f) {
            km.has_joy = true;
            km.jx = x;
            km.jy = y;
            km.jr = r;
        } else if (sscanf(line, "aim %f %f %f", &x, &y, &r) == 3
                && in_unit(x) && in_unit(y) && r >= 0.1f && r <= 10) {
            km.has_aim = true;
            km.ax = x;
            km.ay = y;
            km.sens = r;
        } else if (sscanf(line, "key %31s %f %f", name, &x, &y) == 3
                && in_unit(x) && in_unit(y) && km.count < MAX_KEYS
                && key_from_name(name) != SDLK_UNKNOWN) {
            km.keys[km.count].key = key_from_name(name);
            km.keys[km.count].x = x;
            km.keys[km.count].y = y;
            ++km.count;
        } else {
            LOGW("Ignored profile line: %s", line);
        }
    }
    fclose(f);
    sens_file(&f, "r");
    if (f) {
        float v;
        if (fscanf(f, "%f", &v) == 1 && v >= 0.1f && v <= 10) {
            km.sens = v;
        }
        fclose(f);
    }
    km.enabled = km.has_joy || km.has_aim || km.count;
    LOGI("Keymap %s (F8 toggles)", km.enabled ? "enabled" : "empty");
}

static void
touch(struct sc_controller *c, struct sc_size frame, uint64_t id,
      enum android_motionevent_action action, float x, float y) {
    struct sc_control_msg msg = {
        .type = SC_CONTROL_MSG_TYPE_INJECT_TOUCH_EVENT,
        .inject_touch_event = {
            .action = action,
            .pointer_id = id,
            .position = {
                .screen_size = frame,
                .point = {x * frame.width, y * frame.height},
            },
            .pressure = action == AMOTION_EVENT_ACTION_UP ? 0.f : 1.f,
        },
    };
    if (!sc_controller_push_msg(c, &msg)) {
        LOGW("Could not send mapped touch");
    }
}

static void
update_joystick(struct sc_controller *c, struct sc_size frame) {
    float dx = km.dir[3] - km.dir[1];
    float dy = km.dir[2] - km.dir[0];
    if (!dx && !dy) {
        if (km.joy_down) {
            touch(c, frame, JOY_ID, AMOTION_EVENT_ACTION_UP, km.jx, km.jy);
            km.joy_down = false;
        }
        return;
    }
    if (!km.joy_down) {
        touch(c, frame, JOY_ID, AMOTION_EVENT_ACTION_DOWN, km.jx, km.jy);
        km.joy_down = true;
    }
    float len = dx && dy ? 1.41421356f : 1.f;
    float x = km.jx + dx / len * km.jr * frame.height / frame.width;
    float y = km.jy + dy / len * km.jr;
    touch(c, frame, JOY_ID, AMOTION_EVENT_ACTION_MOVE,
          SDL_clamp(x, 0, 1), SDL_clamp(y, 0, 1));
}

static void
stop_aim(struct sc_controller *c, struct sc_size frame) {
    if (km.aim_down) {
        touch(c, frame, AIM_ID, AMOTION_EVENT_ACTION_UP, km.cx, km.cy);
        km.aim_down = false;
    }
    if (km.win) {
        SDL_SetWindowRelativeMouseMode(km.win, false);
        km.win = NULL;
    }
}

static void
press(struct sc_controller *c, struct sc_size frame, int i, bool down) {
    if (km.keys[i].down != down) {
        km.keys[i].down = down;
        touch(c, frame, JOY_ID + 1 + i,
              down ? AMOTION_EVENT_ACTION_DOWN : AMOTION_EVENT_ACTION_UP,
              km.keys[i].x, km.keys[i].y);
    }
}

bool
sc_keymap_handle_mouse(struct sc_controller *c, struct sc_size frame,
                       const SDL_Event *ev) {
    if (!km.win || !frame.width || !frame.height) {
        return false;
    }
    if (ev->type == SDL_EVENT_MOUSE_MOTION) {
        float dx = ev->motion.xrel * km.sens / frame.width;
        float dy = ev->motion.yrel * km.sens / frame.height;
        // Lift and recenter when the drag goes too far from the aim point
        if (km.aim_down && (SDL_fabsf(km.cx + dx - km.ax) > 0.2f
                         || SDL_fabsf(km.cy + dy - km.ay) > 0.2f)) {
            touch(c, frame, AIM_ID, AMOTION_EVENT_ACTION_UP, km.cx, km.cy);
            km.aim_down = false;
        }
        if (!km.aim_down) {
            km.cx = km.ax;
            km.cy = km.ay;
            km.aim_down = true;
            touch(c, frame, AIM_ID, AMOTION_EVENT_ACTION_DOWN, km.cx, km.cy);
        }
        km.cx = SDL_clamp(km.cx + dx, 0, 1);
        km.cy = SDL_clamp(km.cy + dy, 0, 1);
        touch(c, frame, AIM_ID, AMOTION_EVENT_ACTION_MOVE, km.cx, km.cy);
    } else if (ev->type == SDL_EVENT_MOUSE_BUTTON_DOWN
            || ev->type == SDL_EVENT_MOUSE_BUTTON_UP) {
        SDL_Keycode code = 0x7fff0000 + ev->button.button;
        for (int i = 0; i < km.count; ++i) {
            if (km.keys[i].key == code) {
                press(c, frame, i, ev->button.down);
            }
        }
    }
    return true; // while aiming, the mouse belongs to the keymap
}

void
sc_keymap_release_all(struct sc_controller *c, struct sc_size frame) {
    if (!frame.width || !frame.height) {
        return;
    }
    stop_aim(c, frame);
    memset(km.dir, 0, sizeof(km.dir));
    update_joystick(c, frame);
    for (int i = 0; i < km.count; ++i) {
        press(c, frame, i, false);
    }
}

bool
sc_keymap_handle_key(struct sc_controller *c, struct sc_size frame,
                     const SDL_KeyboardEvent *ev) {
    if (!km.loaded) {
        load();
    }
    if ((!km.has_joy && !km.has_aim && !km.count) || !frame.width || !frame.height) {
        return false;
    }
    if (ev->key == SDLK_F8) {
        if (ev->down && !ev->repeat) {
            sc_keymap_release_all(c, frame);
            km.enabled = !km.enabled;
            LOGI("Keymap %s", km.enabled ? "enabled" : "disabled");
        }
        return true;
    }
    // Leave scrcpy shortcuts alone (but always process key releases)
    if (!km.enabled
            || (ev->down && (ev->mod & (SDL_KMOD_ALT | SDL_KMOD_GUI)))) {
        return false;
    }
    if (km.has_aim && km.enabled
            && (ev->key == SDLK_PAGEUP || ev->key == SDLK_PAGEDOWN)) {
        if (ev->down) {
            change_sens(ev->key == SDLK_PAGEUP ? 0.1f : -0.1f);
        }
        return true;
    }
    if (ev->key == SDLK_F9 && km.has_aim) {
        if (ev->down && !ev->repeat) {
            if (km.win) {
                stop_aim(c, frame);
            } else {
                SDL_Window *w = SDL_GetKeyboardFocus();
                if (w && SDL_SetWindowRelativeMouseMode(w, true)) {
                    km.win = w;
                }
            }
        }
        return true;
    }
    static const SDL_Keycode wasd[] = {SDLK_W, SDLK_A, SDLK_S, SDLK_D};
    for (int i = 0; km.has_joy && i < 4; ++i) {
        if (ev->key == wasd[i]) {
            if (!ev->repeat) {
                km.dir[i] = ev->down;
                update_joystick(c, frame);
            }
            return true;
        }
    }
    for (int i = 0; i < km.count; ++i) {
        if (ev->key == km.keys[i].key) {
            press(c, frame, i, ev->down);
            return true;
        }
    }
    return false;
}
