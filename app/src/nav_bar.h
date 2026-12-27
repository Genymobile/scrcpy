#ifndef SC_NAV_BAR_H
#define SC_NAV_BAR_H

#include "common.h"

#include <SDL3/SDL.h>

#include "coords.h"

enum sc_nav_button {
    SC_NAV_NONE,
    SC_NAV_RECENTS,
    SC_NAV_HOME,
    SC_NAV_BACK,
};

struct sc_nav_bar {
    SDL_FRect rect;
    enum sc_nav_button pressed;
    enum sc_nav_button hovered;
};

// Include the bar in the window aspect ratio, in video pixels.
struct sc_size
sc_nav_bar_add_height(struct sc_size video);

// Split the fitted rectangle into the video and the bar below it.
void
sc_nav_bar_layout(struct sc_nav_bar *bar, SDL_FRect *rect,
                  uint16_t video_height, uint16_t total_height);

enum sc_nav_button
sc_nav_bar_hit_test(const struct sc_nav_bar *bar, float x, float y);

// Return true if the event was consumed. Activate only on matching release.
bool
sc_nav_bar_handle_event(struct sc_nav_bar *bar, const SDL_Event *event,
                        float scale, enum sc_nav_button *clicked);

void
sc_nav_bar_render(const struct sc_nav_bar *bar, SDL_Renderer *renderer);

#endif
