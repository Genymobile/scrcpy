#include "nav_bar.h"

struct sc_size
sc_nav_bar_add_height(struct sc_size video) {
    // The short edge stays the same when the device rotates.
    uint16_t height = MAX(1, MIN(video.width, video.height) / 10);
    video.height += MIN(height, UINT16_MAX - video.height);
    return video;
}

void
sc_nav_bar_layout(struct sc_nav_bar *bar, SDL_FRect *rect,
                  uint16_t video_height, uint16_t total_height) {
    float height = rect->h * (total_height - video_height) / total_height;
    rect->h -= height;
    bar->rect = (SDL_FRect) {rect->x, rect->y + rect->h, rect->w, height};
}

enum sc_nav_button
sc_nav_bar_hit_test(const struct sc_nav_bar *bar, float x, float y) {
    const SDL_FRect *r = &bar->rect;
    if (x < r->x || x >= r->x + r->w || y < r->y || y >= r->y + r->h) {
        return SC_NAV_NONE;
    }
    float relative = (x - r->x) / r->w;
    return relative < 1.f / 3 ? SC_NAV_RECENTS
         : relative < 2.f / 3 ? SC_NAV_HOME
                             : SC_NAV_BACK;
}

bool
sc_nav_bar_handle_event(struct sc_nav_bar *bar, const SDL_Event *event,
                        float scale, enum sc_nav_button *clicked) {
    *clicked = SC_NAV_NONE;
    switch (event->type) {
        case SDL_EVENT_MOUSE_MOTION:
            if (event->motion.which == SDL_TOUCH_MOUSEID) {
                return false;
            }
            bar->hovered = sc_nav_bar_hit_test(bar, event->motion.x * scale,
                                                event->motion.y * scale);
            // A drag started on the video still belongs to the video.
            return bar->pressed || (bar->hovered && !event->motion.state);
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP: {
            const SDL_MouseButtonEvent *b = &event->button;
            if (b->which == SDL_TOUCH_MOUSEID || b->button != SDL_BUTTON_LEFT) {
                return false;
            }
            bar->hovered = sc_nav_bar_hit_test(bar, b->x * scale, b->y * scale);
            if (event->type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
                bar->pressed = bar->hovered;
                return bar->pressed != SC_NAV_NONE;
            }
            if (!bar->pressed) {
                return false;
            }
            if (bar->pressed == bar->hovered) {
                *clicked = bar->pressed;
            }
            bar->pressed = SC_NAV_NONE;
            return true;
        }
        case SDL_EVENT_MOUSE_WHEEL:
            return sc_nav_bar_hit_test(bar, event->wheel.mouse_x * scale,
                                       event->wheel.mouse_y * scale) != SC_NAV_NONE;
        case SDL_EVENT_WINDOW_FOCUS_LOST:
            bar->pressed = SC_NAV_NONE;
            // fall through
        case SDL_EVENT_WINDOW_MOUSE_LEAVE:
            bar->hovered = SC_NAV_NONE;
            break;
    }
    return false;
}

void
sc_nav_bar_render(const struct sc_nav_bar *bar, SDL_Renderer *renderer) {
    const SDL_FRect *r = &bar->rect;
    SDL_SetRenderDrawColor(renderer, 20, 20, 20, 255);
    SDL_RenderFillRect(renderer, r);

    float width = r->w / 3;
    if (bar->hovered && (!bar->pressed || bar->pressed == bar->hovered)) {
        SDL_FRect highlight = *r;
        highlight.x += (bar->hovered - 1) * width;
        highlight.w = width;
        uint8_t shade = bar->pressed ? 80 : 46;
        SDL_SetRenderDrawColor(renderer, shade, shade, shade, 255);
        SDL_RenderFillRect(renderer, &highlight);
    }

    // Draw the icons in window orientation, independent of video rotation.
    float y = r->y + r->h / 2;
    float radius = MIN(width, r->h) / 5;
    float x = r->x + width / 2;
    SDL_FRect square = {x - radius, y - radius, 2 * radius, 2 * radius};
    SDL_SetRenderDrawColor(renderer, 230, 230, 230, 255);
    SDL_RenderFillRect(renderer, &square);

    const SDL_FColor color = {0.9f, 0.9f, 0.9f, 1.f};
    x += width;
    enum { SEGMENTS = 32 };
    SDL_Vertex circle[SEGMENTS];
    int indices[(SEGMENTS - 2) * 3];
    for (unsigned i = 0; i < SEGMENTS; ++i) {
        float angle = i * (2.f * SDL_PI_F / SEGMENTS);
        circle[i] = (SDL_Vertex) {
            .position = {x + radius * SDL_cosf(angle),
                         y + radius * SDL_sinf(angle)},
            .color = color,
        };
        if (i >= 2) {
            unsigned j = (i - 2) * 3;
            indices[j] = 0;
            indices[j + 1] = i - 1;
            indices[j + 2] = i;
        }
    }
    SDL_RenderGeometry(renderer, NULL, circle, SEGMENTS, indices,
                       ARRAY_LEN(indices));

    x += width;
    SDL_Vertex triangle[] = {
        {.position = {x - radius, y}, .color = color},
        {.position = {x + radius, y - radius}, .color = color},
        {.position = {x + radius, y + radius}, .color = color},
    };
    SDL_RenderGeometry(renderer, NULL, triangle, 3, NULL, 0);
}
