#include "common.h"

#include <assert.h>

#include "nav_bar.h"

int
main(int argc, char *argv[]) {
    (void) argc;
    (void) argv;

    struct sc_size portrait = sc_nav_bar_add_height((struct sc_size) {720, 1560});
    assert(portrait.width == 720 && portrait.height == 1632);
    struct sc_size landscape = sc_nav_bar_add_height((struct sc_size) {1560, 720});
    assert(landscape.width == 1560 && landscape.height == 792);

    struct sc_nav_bar bar = {0};
    SDL_FRect rect = {40, 20, 360, 816};
    sc_nav_bar_layout(&bar, &rect, 1560, portrait.height);
    assert(rect.h == 780 && bar.rect.y == 800 && bar.rect.h == 36);
    assert(sc_nav_bar_hit_test(&bar, 40, 799) == SC_NAV_NONE);
    assert(sc_nav_bar_hit_test(&bar, 39, 810) == SC_NAV_NONE);
    assert(sc_nav_bar_hit_test(&bar, 40, 800) == SC_NAV_RECENTS);
    assert(sc_nav_bar_hit_test(&bar, 160, 800) == SC_NAV_HOME);
    assert(sc_nav_bar_hit_test(&bar, 280, 800) == SC_NAV_BACK);
    assert(sc_nav_bar_hit_test(&bar, 399, 835) == SC_NAV_BACK);
    assert(sc_nav_bar_hit_test(&bar, 400, 835) == SC_NAV_NONE);
    assert(sc_nav_bar_hit_test(&bar, 399, 836) == SC_NAV_NONE);

    // Mouse coordinates are in logical units on high-density displays.
    SDL_Event event = {0};
    event.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    event.button.button = SDL_BUTTON_LEFT;
    event.button.x = 180;
    event.button.y = 405;
    enum sc_nav_button clicked;
    assert(sc_nav_bar_handle_event(&bar, &event, 2, &clicked));
    assert(!clicked && bar.pressed == SC_NAV_BACK);
    event.type = SDL_EVENT_MOUSE_BUTTON_UP;
    assert(sc_nav_bar_handle_event(&bar, &event, 2, &clicked));
    assert(clicked == SC_NAV_BACK && !bar.pressed);

    // Dragging off a button cancels it. Dragging onto it must not steal
    // the release of a touch that started on the video.
    event.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    assert(sc_nav_bar_handle_event(&bar, &event, 2, &clicked));
    event.type = SDL_EVENT_MOUSE_BUTTON_UP;
    event.button.y = 200;
    assert(sc_nav_bar_handle_event(&bar, &event, 2, &clicked));
    assert(!clicked);
    event.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    assert(!sc_nav_bar_handle_event(&bar, &event, 2, &clicked));
    event.type = SDL_EVENT_MOUSE_BUTTON_UP;
    event.button.y = 405;
    assert(!sc_nav_bar_handle_event(&bar, &event, 2, &clicked));
    assert(!clicked);
    return 0;
}
