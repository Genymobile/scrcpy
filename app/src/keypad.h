#ifndef SC_KEYPAD_H
#define SC_KEYPAD_H

#include "common.h"

#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <SDL3/SDL_events.h>

static inline bool
sc_keypad_has_matching_text(const SDL_KeyboardEvent *key) {
    // X11 may send a digit even when the key event lacks SDL_KMOD_NUM.
    // Only consider the next keyboard event, and leave it in the queue.
    SDL_Event next;
    if (SDL_PeepEvents(&next, 1, SDL_PEEKEVENT, SDL_EVENT_KEY_DOWN,
                       SDL_EVENT_TEXT_INPUT) != 1
            || next.type != SDL_EVENT_TEXT_INPUT
            || next.text.windowID != key->windowID) {
        return false;
    }

    const char *text = next.text.text;
    if (!text || !text[0] || text[1]) {
        return false;
    }
    if (key->key == SDLK_KP_PERIOD) {
        return text[0] == '.' || text[0] == ',';
    }
    return text[0] == "1234567890"[key->key - SDLK_KP_1];
}

static inline bool
sc_keypad_uses_text(uint16_t *keys, const SDL_KeyboardEvent *key) {
    assert(key->key >= SDLK_KP_1 && key->key <= SDLK_KP_PERIOD);
    // Remember the decision for repeats and the matching key up, even
    // when several keypad keys are held simultaneously.
    uint16_t bit = 1u << (key->key - SDLK_KP_1);
    if (key->type == SDL_EVENT_KEY_UP) {
        bool was_text = *keys & bit;
        *keys &= ~bit;
        return was_text;
    }
    if (!key->repeat) {
        *keys &= ~bit;
        if (sc_keypad_has_matching_text(key)) {
            *keys |= bit;
        }
    }
    return *keys & bit;
}

#endif
