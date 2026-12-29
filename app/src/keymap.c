#include "keymap.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL3/SDL_keyboard.h>

#include "util/log.h"

#define MAX_KEYS 8 // the server handles 10 pointers
#define JOY_ID 100

static struct {
    bool loaded, enabled, has_joy, joy_down;
    float jx, jy, jr; // position 0..1, radius as a fraction of height
    bool dir[4];      // W A S D
    int count;
    struct { SDL_Keycode key; float x, y; bool down; } keys[MAX_KEYS];
} km;

static bool
in_unit(float v) {
    return v >= 0 && v <= 1;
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
        } else if (sscanf(line, "key %31s %f %f", name, &x, &y) == 3
                && in_unit(x) && in_unit(y) && km.count < MAX_KEYS
                && SDL_GetKeyFromName(name) != SDLK_UNKNOWN) {
            km.keys[km.count].key = SDL_GetKeyFromName(name);
            km.keys[km.count].x = x;
            km.keys[km.count].y = y;
            ++km.count;
        } else {
            LOGW("Ignored profile line: %s", line);
        }
    }
    fclose(f);
    km.enabled = km.has_joy || km.count;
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

void
sc_keymap_release_all(struct sc_controller *c, struct sc_size frame) {
    if (!frame.width || !frame.height) {
        return;
    }
    memset(km.dir, 0, sizeof(km.dir));
    update_joystick(c, frame);
    for (int i = 0; i < km.count; ++i) {
        if (km.keys[i].down) {
            touch(c, frame, JOY_ID + 1 + i, AMOTION_EVENT_ACTION_UP,
                  km.keys[i].x, km.keys[i].y);
            km.keys[i].down = false;
        }
    }
}

bool
sc_keymap_handle_key(struct sc_controller *c, struct sc_size frame,
                     const SDL_KeyboardEvent *ev) {
    if (!km.loaded) {
        load();
    }
    if ((!km.has_joy && !km.count) || !frame.width || !frame.height) {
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
            if (km.keys[i].down != ev->down) {
                km.keys[i].down = ev->down;
                touch(c, frame, JOY_ID + 1 + i,
                      ev->down ? AMOTION_EVENT_ACTION_DOWN
                               : AMOTION_EVENT_ACTION_UP,
                      km.keys[i].x, km.keys[i].y);
            }
            return true;
        }
    }
    return false;
}
