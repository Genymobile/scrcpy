#ifndef SC_KEYMAP_H
#define SC_KEYMAP_H
#include "common.h"
#include <SDL3/SDL_events.h>
#include "controller.h"
#include "coords.h"
// Manual keymapping: one physical key drives one finger. No macros.
// Returns true if the event was consumed.
bool
sc_keymap_handle_key(struct sc_controller *c, struct sc_size frame,
                     const SDL_KeyboardEvent *ev);
bool
sc_keymap_handle_mouse(struct sc_controller *c, struct sc_size frame,
                       const SDL_Event *ev);
void
sc_keymap_release_all(struct sc_controller *c, struct sc_size frame);
#endif
