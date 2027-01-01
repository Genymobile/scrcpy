#include "common.h"

#include <assert.h>
#include <SDL3/SDL_init.h>

#include "keypad.h"

static void
test_keypad(void) {
    uint16_t keys = 0;
    SDL_KeyboardEvent key = {.type = SDL_EVENT_KEY_DOWN, .key = SDLK_KP_3};
    SDL_Event next = {.text = {.type = SDL_EVENT_TEXT_INPUT, .text = "3"}};

    // Navigation without a text event must still send Page Down.
    assert(!sc_keypad_uses_text(&keys, &key));

    // Even without Num Lock, the digit alone must be sent.
    assert(SDL_PushEvent(&next));
    assert(sc_keypad_uses_text(&keys, &key));
    assert(SDL_HasEvent(SDL_EVENT_TEXT_INPUT));
    SDL_FlushEvent(SDL_EVENT_TEXT_INPUT);
    key.repeat = true;
    assert(sc_keypad_uses_text(&keys, &key));
    key.repeat = false;

    // A second key can navigate while the first is held.
    key.key = SDLK_KP_1;
    assert(!sc_keypad_uses_text(&keys, &key));
    key.type = SDL_EVENT_KEY_UP;
    assert(!sc_keypad_uses_text(&keys, &key));
    key.key = SDLK_KP_3;
    assert(sc_keypad_uses_text(&keys, &key));
    assert(!keys);

    // Do not attribute text from another key to this key.
    key.type = SDL_EVENT_KEY_DOWN;
    SDL_Event other = {.key = {.type = SDL_EVENT_KEY_DOWN, .key = SDLK_3}};
    assert(SDL_PushEvent(&other));
    assert(SDL_PushEvent(&next));
    assert(!sc_keypad_uses_text(&keys, &key));
    SDL_FlushEvent(SDL_EVENT_KEY_DOWN);
    key.key = SDLK_KP_PERIOD;
    assert(!sc_keypad_uses_text(&keys, &key));
    SDL_FlushEvent(SDL_EVENT_TEXT_INPUT);

    next.text.text = ",";
    assert(SDL_PushEvent(&next));
    assert(sc_keypad_uses_text(&keys, &key));
    SDL_FlushEvent(SDL_EVENT_TEXT_INPUT);
}

int main(int argc, char *argv[]) {
    (void) argc;
    (void) argv;

    assert(SDL_Init(SDL_INIT_EVENTS));
    test_keypad();
    SDL_Quit();
    return 0;
}
