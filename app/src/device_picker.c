#include "device_picker.h"

#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL3/SDL.h>

#include "events.h"
#include "icon.h"
#include "picker_font.h"
#include "util/log.h"
#include "util/sdl.h"
#include "util/thread.h"

#define PICKER_WIN_W 460
#define PICKER_PAD 20
#define PICKER_HEADER_H 68
#define PICKER_LIST_Y 82
#define PICKER_CARD_H 58
#define PICKER_CARD_GAP 10
#define PICKER_MAX_VISIBLE_ROWS 6
#define PICKER_FOOTER_GAP 14
#define PICKER_FOOTER_H 42
#define PICKER_CANCEL_W 88
#define PICKER_CANCEL_H 30
#define PICKER_RADIUS 10.0f
#define PICKER_CORNER_SEGS 6

struct picker_colors {
    SDL_Color bg;
    SDL_Color divider;
    SDL_Color card_bg;
    SDL_Color card_border;
    SDL_Color card_hover_bg;
    SDL_Color card_hover_border;
    SDL_Color card_sel_bg;
    SDL_Color card_sel_border;
    SDL_Color card_press_bg;
    SDL_Color accent;
    SDL_Color text_primary;
    SDL_Color text_secondary;
    SDL_Color text_muted;
    SDL_Color btn_bg;
    SDL_Color btn_border;
    SDL_Color btn_hover_bg;
    SDL_Color btn_hover_border;
    SDL_Color scroll_track;
    SDL_Color scroll_thumb;
};

struct sc_device_picker_task {
    const char *title;
    const char *header;
    const struct sc_device_picker_item *items;
    size_t count;
    struct sc_intr *intr;
    enum sc_device_picker_result result;
    size_t selected_index;
};

static struct picker_colors
get_theme_colors(void) {
    if (SDL_GetSystemTheme() == SDL_SYSTEM_THEME_LIGHT) {
        return (struct picker_colors) {
            .bg = {246, 247, 249, 255},
            .divider = {222, 225, 232, 255},
            .card_bg = {255, 255, 255, 255},
            .card_border = {216, 220, 228, 255},
            .card_hover_bg = {240, 247, 243, 255},
            .card_hover_border = {152, 206, 176, 255},
            .card_sel_bg = {234, 248, 240, 255},
            .card_sel_border = {34, 168, 98, 255},
            .card_press_bg = {216, 242, 228, 255},
            .accent = {34, 168, 98, 255},
            .text_primary = {24, 28, 34, 255},
            .text_secondary = {96, 104, 118, 255},
            .text_muted = {134, 142, 156, 255},
            .btn_bg = {255, 255, 255, 255},
            .btn_border = {204, 208, 218, 255},
            .btn_hover_bg = {236, 238, 244, 255},
            .btn_hover_border = {170, 176, 188, 255},
            .scroll_track = {230, 233, 240, 255},
            .scroll_thumb = {180, 186, 198, 255},
        };
    }

    return (struct picker_colors) {
        .bg = {28, 29, 34, 255},
        .divider = {54, 56, 66, 255},
        .card_bg = {40, 42, 50, 255},
        .card_border = {62, 65, 76, 255},
        .card_hover_bg = {46, 54, 56, 255},
        .card_hover_border = {74, 130, 102, 255},
        .card_sel_bg = {38, 58, 50, 255},
        .card_sel_border = {61, 220, 132, 255},
        .card_press_bg = {34, 72, 56, 255},
        .accent = {61, 220, 132, 255},
        .text_primary = {242, 244, 248, 255},
        .text_secondary = {168, 174, 186, 255},
        .text_muted = {120, 126, 140, 255},
        .btn_bg = {48, 50, 58, 255},
        .btn_border = {76, 80, 92, 255},
        .btn_hover_bg = {64, 67, 78, 255},
        .btn_hover_border = {104, 108, 122, 255},
        .scroll_track = {40, 42, 50, 255},
        .scroll_thumb = {86, 90, 104, 255},
    };
}

static SDL_FColor
to_fcolor(SDL_Color c) {
    return (SDL_FColor) {
        .r = c.r / 255.0f,
        .g = c.g / 255.0f,
        .b = c.b / 255.0f,
        .a = c.a / 255.0f,
    };
}

static void
apply_list_clip(SDL_Renderer *renderer, bool enable, float list_h,
                float scale, float density) {
    if (!enable) {
        SDL_SetRenderClipRect(renderer, NULL);
        return;
    }
    float k = density / scale;
    SDL_Rect r = {
        .x = (int) (PICKER_PAD * k),
        .y = (int) (PICKER_LIST_Y * k),
        .w = (int) ((PICKER_WIN_W - 2 * PICKER_PAD) * k),
        .h = (int) (list_h * k),
    };
    SDL_SetRenderClipRect(renderer, &r);
}

static void
render_rounded_rect_fill(SDL_Renderer *renderer, SDL_FRect rect, float radius,
                         SDL_Color color, float density) {
    float x = rect.x * density;
    float y = rect.y * density;
    float w = rect.w * density;
    float h = rect.h * density;
    float r = radius * density;

    if (r > w * 0.5f) {
        r = w * 0.5f;
    }
    if (r > h * 0.5f) {
        r = h * 0.5f;
    }
    if (r < 0.0f) {
        r = 0.0f;
    }

    const int per_corner = PICKER_CORNER_SEGS + 1;
    const int ring_count = 4 * per_corner;
    SDL_Vertex verts[1 + 4 * (PICKER_CORNER_SEGS + 1)];
    int indices[3 * 4 * (PICKER_CORNER_SEGS + 1)];

    SDL_FColor fc = to_fcolor(color);

    verts[0].position.x = x + w * 0.5f;
    verts[0].position.y = y + h * 0.5f;
    verts[0].color = fc;
    verts[0].tex_coord.x = 0.0f;
    verts[0].tex_coord.y = 0.0f;

    const float pi_half = 1.57079632679f;
    const float centers[4][2] = {
        {x + w - r, y + r},         // top-right
        {x + w - r, y + h - r},     // bottom-right
        {x + r,     y + h - r},     // bottom-left
        {x + r,     y + r},         // top-left
    };
    const float start_angles[4] = {
        -pi_half,
        0.0f,
        pi_half,
        2.0f * pi_half,
    };

    int v = 1;
    for (int corner = 0; corner < 4; ++corner) {
        for (int s = 0; s <= PICKER_CORNER_SEGS; ++s) {
            float angle = start_angles[corner] +
                          pi_half * ((float) s / (float) PICKER_CORNER_SEGS);
            verts[v].position.x = centers[corner][0] + SDL_cosf(angle) * r;
            verts[v].position.y = centers[corner][1] + SDL_sinf(angle) * r;
            verts[v].color = fc;
            verts[v].tex_coord.x = 0.0f;
            verts[v].tex_coord.y = 0.0f;
            ++v;
        }
    }

    int idx = 0;
    for (int i = 0; i < ring_count; ++i) {
        int next = (i + 1) % ring_count;
        indices[idx++] = 0;
        indices[idx++] = 1 + i;
        indices[idx++] = 1 + next;
    }

    SDL_SetRenderScale(renderer, 1.0f, 1.0f);
    SDL_RenderGeometry(renderer, NULL, verts, 1 + ring_count, indices, idx);
}

static void
render_rounded_card(SDL_Renderer *renderer, SDL_FRect rect, float radius,
                    float border_w, SDL_Color fill, SDL_Color border,
                    float density) {
    render_rounded_rect_fill(renderer, rect, radius, border, density);
    SDL_FRect inner = {
        .x = rect.x + border_w,
        .y = rect.y + border_w,
        .w = rect.w - 2.0f * border_w,
        .h = rect.h - 2.0f * border_w,
    };
    float inner_r = radius - border_w;
    if (inner_r < 0.0f) {
        inner_r = 0.0f;
    }
    render_rounded_rect_fill(renderer, inner, inner_r, fill, density);
}

static void
sanitize_ascii_fallback(const char *src, char *dst, size_t cap) {
    size_t out = 0;
    const unsigned char *p = (const unsigned char *) src;
    while (*p && out + 1 < cap) {
        if (p[0] < 0x80) {
            dst[out++] = (char) p[0];
            p += 1;
        } else if (p[0] == 0xC2 && p[1] == 0xB7) {
            // Middle dot -> ASCII separator in debug font fallback
            dst[out++] = '|';
            p += 2;
        } else {
            // Skip remaining UTF-8 continuation bytes
            dst[out++] = '?';
            p += 1;
            while ((*p & 0xC0) == 0x80) {
                p += 1;
            }
        }
    }
    dst[out] = '\0';
}

static void
draw_debug_text_fallback(SDL_Renderer *renderer, float x, float y, float max_w,
                         float pt_size, SDL_Color color, const char *text,
                         float density, bool clip_list, float list_h) {
    char ascii[256];
    sanitize_ascii_fallback(text, ascii, sizeof(ascii));

    float text_scale = (pt_size >= 14.0f) ? 1.5f : 1.0f;
    float char_w = (float) SDL_DEBUG_TEXT_FONT_CHARACTER_SIZE * text_scale;
    size_t max_chars = (max_w > char_w) ? (size_t) (max_w / char_w) : 1;
    if (max_chars >= sizeof(ascii)) {
        max_chars = sizeof(ascii) - 1;
    }

    size_t len = strlen(ascii);
    if (len > max_chars) {
        if (max_chars >= 4) {
            memcpy(ascii + max_chars - 3, "...", 4);
        } else {
            ascii[max_chars] = '\0';
        }
    }

    float render_scale = density * text_scale;
    SDL_SetRenderDrawColor(renderer, color.r, color.g, color.b, color.a);
    SDL_SetRenderScale(renderer, render_scale, render_scale);
    apply_list_clip(renderer, clip_list, list_h, render_scale, density);
    SDL_RenderDebugText(renderer, x / text_scale, y / text_scale, ascii);
}

static void
draw_text(struct sc_picker_font *font, SDL_Renderer *renderer, float x, float y,
          float max_w, float pt_size, bool bold, SDL_Color color,
          const char *text, float density, bool clip_list, float list_h) {
    if (!text || !text[0]) {
        return;
    }

    if (font) {
        SDL_SetRenderScale(renderer, 1.0f, 1.0f);
        apply_list_clip(renderer, clip_list, list_h, 1.0f, density);
        if (sc_picker_font_draw(font, renderer, x * density, y * density,
                                max_w * density, pt_size * density, bold, color,
                                text)) {
            return;
        }
    }

    draw_debug_text_fallback(renderer, x, y, max_w, pt_size, color, text,
                             density, clip_list, list_h);
}

static bool
point_in_rect(float px, float py, SDL_FRect r) {
    return px >= r.x && px < r.x + r.w && py >= r.y && py < r.y + r.h;
}

static float
compute_list_height(size_t visible_rows) {
    return (float) visible_rows * PICKER_CARD_H +
           (float) (visible_rows - 1) * PICKER_CARD_GAP;
}

static float
compute_content_height(size_t count) {
    return (float) count * PICKER_CARD_H +
           (float) (count - 1) * PICKER_CARD_GAP;
}

static SDL_FRect
get_cancel_rect(float footer_y) {
    return (SDL_FRect) {
        .x = PICKER_WIN_W - PICKER_PAD - PICKER_CANCEL_W,
        .y = footer_y + 4.0f,
        .w = PICKER_CANCEL_W,
        .h = PICKER_CANCEL_H,
    };
}

static SDL_FRect
get_card_rect(size_t index, float card_w, float scroll_y) {
    return (SDL_FRect) {
        .x = PICKER_PAD,
        .y = PICKER_LIST_Y + (float) index * (PICKER_CARD_H + PICKER_CARD_GAP)
             - scroll_y,
        .w = card_w,
        .h = PICKER_CARD_H,
    };
}

static float
clamp_scroll(float scroll_y, float max_scroll) {
    if (scroll_y < 0.0f) {
        return 0.0f;
    }
    if (scroll_y > max_scroll) {
        return max_scroll;
    }
    return scroll_y;
}

static float
ensure_visible(size_t index, float scroll_y, float list_h, float max_scroll) {
    float top = (float) index * (PICKER_CARD_H + PICKER_CARD_GAP);
    float bottom = top + PICKER_CARD_H;
    if (top < scroll_y) {
        scroll_y = top;
    } else if (bottom > scroll_y + list_h) {
        scroll_y = bottom - list_h;
    }
    return clamp_scroll(scroll_y, max_scroll);
}

static int
hit_test_card(float mx, float my, size_t count, float card_w, float list_h,
              float scroll_y) {
    SDL_FRect list_clip = {
        .x = PICKER_PAD,
        .y = PICKER_LIST_Y,
        .w = card_w,
        .h = list_h,
    };
    if (!point_in_rect(mx, my, list_clip)) {
        return -1;
    }

    for (size_t i = 0; i < count; ++i) {
        SDL_FRect r = get_card_rect(i, card_w, scroll_y);
        if (point_in_rect(mx, my, r)) {
            return (int) i;
        }
    }
    return -1;
}

static void
render_picker(SDL_Renderer *renderer, SDL_Window *window,
              struct sc_picker_font *font, SDL_Texture *icon_tex,
              const struct sc_device_picker_task *task, size_t selected_idx,
              int hovered_idx, int pressed_idx, bool cancel_hovered,
              bool cancel_pressed, float scroll_y, float max_scroll,
              float list_h, float footer_y, float card_w) {
    float density = SDL_GetWindowPixelDensity(window);
    if (density <= 0.0f) {
        density = 1.0f;
    }

    struct picker_colors c = get_theme_colors();

    SDL_SetRenderScale(renderer, 1.0f, 1.0f);
    SDL_SetRenderClipRect(renderer, NULL);
    SDL_SetRenderDrawColor(renderer, c.bg.r, c.bg.g, c.bg.b, c.bg.a);
    SDL_RenderClear(renderer);

    // Header: scrcpy icon + title + subtitle
    float text_x = PICKER_PAD;
    if (icon_tex) {
        SDL_FRect icon_dst = {
            .x = PICKER_PAD * density,
            .y = 14.0f * density,
            .w = 40.0f * density,
            .h = 40.0f * density,
        };
        SDL_SetRenderScale(renderer, 1.0f, 1.0f);
        SDL_RenderTexture(renderer, icon_tex, NULL, &icon_dst);
        text_x = PICKER_PAD + 40.0f + 12.0f;
    }

    float header_max_w = PICKER_WIN_W - text_x - PICKER_PAD;
    draw_text(font, renderer, text_x, 12.0f, header_max_w, 17.0f, true,
              c.text_primary, task->title, density, false, 0.0f);
    draw_text(font, renderer, text_x, 36.0f, header_max_w, 12.5f, false,
              c.text_secondary, task->header, density, false, 0.0f);

    // Divider line
    SDL_SetRenderScale(renderer, density, density);
    SDL_SetRenderDrawColor(renderer, c.divider.r, c.divider.g, c.divider.b,
                           c.divider.a);
    SDL_FRect div_rect = {
        .x = PICKER_PAD,
        .y = PICKER_HEADER_H,
        .w = PICKER_WIN_W - 2 * PICKER_PAD,
        .h = 1.0f,
    };
    SDL_RenderFillRect(renderer, &div_rect);

    bool clip_list = max_scroll > 0.0f;

    for (size_t i = 0; i < task->count; ++i) {
        SDL_FRect card = get_card_rect(i, card_w, scroll_y);
        if (card.y + card.h < PICKER_LIST_Y ||
            card.y > PICKER_LIST_Y + list_h) {
            continue;
        }

        bool is_sel = (i == selected_idx);
        bool is_hov = ((int) i == hovered_idx);
        bool is_press = ((int) i == pressed_idx);

        SDL_Color fill = c.card_bg;
        SDL_Color border = c.card_border;
        float border_w = 1.0f;
        if (is_press) {
            fill = c.card_press_bg;
            border = c.card_sel_border;
            border_w = 1.5f;
        } else if (is_sel) {
            fill = c.card_sel_bg;
            border = c.card_sel_border;
            border_w = 1.5f;
        } else if (is_hov) {
            fill = c.card_hover_bg;
            border = c.card_hover_border;
            border_w = 1.25f;
        }

        SDL_SetRenderScale(renderer, 1.0f, 1.0f);
        apply_list_clip(renderer, clip_list, list_h, 1.0f, density);
        render_rounded_card(renderer, card, PICKER_RADIUS, border_w, fill,
                            border, density);

        if (is_sel) {
            SDL_FRect accent_bar = {
                .x = card.x + 5.0f,
                .y = card.y + 11.0f,
                .w = 3.5f,
                .h = card.h - 22.0f,
            };
            render_rounded_rect_fill(renderer, accent_bar, 1.75f, c.accent,
                                     density);
        }

        float content_x = card.x + 17.0f;
        float right_reserved = (i < 9) ? 34.0f : 14.0f;
        float text_max_w = card.w - 17.0f - right_reserved;

        const char *item_title =
            task->items[i].title ? task->items[i].title : "";
        const char *item_sub = task->items[i].subtitle;

        if (item_sub && item_sub[0]) {
            draw_text(font, renderer, content_x, card.y + 10.0f, text_max_w,
                      14.5f, true, c.text_primary, item_title, density,
                      clip_list, list_h);
            draw_text(font, renderer, content_x, card.y + 32.0f, text_max_w,
                      12.0f, false, c.text_secondary, item_sub, density,
                      clip_list, list_h);
        } else {
            draw_text(font, renderer, content_x, card.y + 20.0f, text_max_w,
                      14.5f, true, c.text_primary, item_title, density,
                      clip_list, list_h);
        }

        if (i < 9) {
            char badge[8];
            snprintf(badge, sizeof(badge), "%" SC_PRIsizet, i + 1);
            float bw = 10.0f;
            float bh = 12.0f;
            if (font) {
                float mw = 0.0f;
                float mh = 0.0f;
                if (sc_picker_font_measure(font, badge, 11.5f * density, false,
                                           &mw, &mh)) {
                    bw = mw / density;
                    bh = mh / density;
                }
            }
            draw_text(font, renderer, card.x + card.w - bw - 14.0f,
                      card.y + (card.h - bh) * 0.5f, bw + 6.0f, 11.5f, false,
                      is_sel ? c.accent : c.text_muted, badge, density,
                      clip_list, list_h);
        }
    }

    SDL_SetRenderScale(renderer, 1.0f, 1.0f);
    SDL_SetRenderClipRect(renderer, NULL);

    // Optional scrollbar
    if (max_scroll > 0.0f) {
        float track_x = PICKER_WIN_W - PICKER_PAD - 5.0f;
        SDL_FRect track = {
            .x = track_x,
            .y = PICKER_LIST_Y,
            .w = 5.0f,
            .h = list_h,
        };
        render_rounded_rect_fill(renderer, track, 2.5f, c.scroll_track,
                                 density);

        float content_h = compute_content_height(task->count);
        float thumb_h = list_h * (list_h / content_h);
        if (thumb_h < 24.0f) {
            thumb_h = 24.0f;
        }
        float thumb_y = PICKER_LIST_Y +
                        (list_h - thumb_h) * (scroll_y / max_scroll);
        SDL_FRect thumb = {
            .x = track_x,
            .y = thumb_y,
            .w = 5.0f,
            .h = thumb_h,
        };
        render_rounded_rect_fill(renderer, thumb, 2.5f, c.scroll_thumb,
                                 density);
    }

    // Footer hint & Cancel button
    draw_text(font, renderer, PICKER_PAD, footer_y + 11.0f,
              PICKER_WIN_W - 2 * PICKER_PAD - PICKER_CANCEL_W - 12.0f, 11.5f,
              false, c.text_muted, "Enter to connect \xc2\xb7 Esc to cancel",
              density, false, 0.0f);

    SDL_FRect cancel_rect = get_cancel_rect(footer_y);
    SDL_Color btn_fill = cancel_pressed ? c.card_hover_bg
                         : (cancel_hovered ? c.btn_hover_bg : c.btn_bg);
    SDL_Color btn_border = (cancel_hovered || cancel_pressed)
                               ? c.btn_hover_border
                               : c.btn_border;
    render_rounded_card(renderer, cancel_rect, 7.0f, 1.0f, btn_fill,
                        btn_border, density);

    float cancel_w = 48.0f;
    float cancel_h = 10.0f;
    if (font) {
        float mw = 0.0f;
        float mh = 0.0f;
        if (sc_picker_font_measure(font, "Cancel", 12.5f * density, false, &mw,
                                   &mh)) {
            cancel_w = mw / density;
            cancel_h = mh / density;
        }
    }
    draw_text(font, renderer,
              cancel_rect.x + (cancel_rect.w - cancel_w) * 0.5f,
              cancel_rect.y + (cancel_rect.h - cancel_h) * 0.5f,
              cancel_rect.w - 8.0f, 12.5f, false, c.text_primary, "Cancel",
              density, false, 0.0f);

    SDL_SetRenderScale(renderer, 1.0f, 1.0f);
    SDL_RenderPresent(renderer);
}

static enum sc_device_picker_result
run_sdl_picker_window(struct sc_device_picker_task *task, size_t *out_index) {
    size_t visible_rows = task->count < PICKER_MAX_VISIBLE_ROWS
                              ? task->count
                              : PICKER_MAX_VISIBLE_ROWS;
    float list_h = compute_list_height(visible_rows);
    float content_h = compute_content_height(task->count);
    float max_scroll = (content_h > list_h) ? (content_h - list_h) : 0.0f;
    float card_w = (max_scroll > 0.0f)
                       ? (PICKER_WIN_W - 2 * PICKER_PAD - 10.0f)
                       : (PICKER_WIN_W - 2 * PICKER_PAD);
    float footer_y = PICKER_LIST_Y + list_h + PICKER_FOOTER_GAP;
    int win_h = (int) (footer_y + PICKER_FOOTER_H + 6.0f);

    uint32_t flags = SDL_WINDOW_HIGH_PIXEL_DENSITY
                     | SDL_WINDOW_HIDDEN
                     | SDL_WINDOW_ALWAYS_ON_TOP;
    SDL_Window *window = sc_sdl_create_window("scrcpy - Select Device",
                                              SDL_WINDOWPOS_CENTERED,
                                              SDL_WINDOWPOS_CENTERED,
                                              PICKER_WIN_W, win_h, flags);
    if (!window) {
        LOGW("Could not create device picker window: %s", SDL_GetError());
        return SC_DEVICE_PICKER_ERROR;
    }

    SDL_Renderer *renderer = SDL_CreateRenderer(window, NULL);
    if (!renderer) {
        LOGW("Could not create device picker renderer: %s", SDL_GetError());
        SDL_DestroyWindow(window);
        return SC_DEVICE_PICKER_ERROR;
    }

    struct sc_picker_font *font = sc_picker_font_create();

    SDL_Texture *icon_tex = NULL;
    SDL_Surface *icon = sc_icon_load(SC_ICON_FILENAME_SCRCPY);
    if (icon) {
        if (!SDL_SetWindowIcon(window, icon)) {
            LOGW("Could not set picker window icon: %s", SDL_GetError());
        }
        icon_tex = SDL_CreateTextureFromSurface(renderer, icon);
        if (icon_tex) {
            SDL_SetTextureScaleMode(icon_tex, SDL_SCALEMODE_LINEAR);
        }
        sc_icon_destroy(icon);
    }

    SDL_Cursor *default_cursor =
        SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_DEFAULT);
    SDL_Cursor *pointer_cursor =
        SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_POINTER);
    bool using_pointer = false;

    size_t selected_idx = 0;
    int hovered_idx = -1;
    int pressed_idx = -1;
    bool cancel_hovered = false;
    bool cancel_pressed = false;
    float scroll_y = 0.0f;

    // Render initial frame before showing to avoid blank flicker
    render_picker(renderer, window, font, icon_tex, task, selected_idx,
                  hovered_idx, pressed_idx, cancel_hovered, cancel_pressed,
                  scroll_y, max_scroll, list_h, footer_y, card_w);

    SDL_ShowWindow(window);
    SDL_RaiseWindow(window);

    SDL_WindowID win_id = SDL_GetWindowID(window);
    SDL_FRect cancel_rect = get_cancel_rect(footer_y);

    enum sc_device_picker_result result = SC_DEVICE_PICKER_CANCELED;
    bool running = true;
    bool dirty = false;

    while (running) {
        if (task->intr && sc_intr_is_interrupted(task->intr)) {
            result = SC_DEVICE_PICKER_CANCELED;
            break;
        }

        SDL_Event event;
        if (!SDL_WaitEventTimeout(&event, 100)) {
            continue;
        }

        do {
            switch (event.type) {
                case SDL_EVENT_QUIT:
                    result = SC_DEVICE_PICKER_CANCELED;
                    running = false;
                    break;
                case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
                    if (event.window.windowID == win_id) {
                        result = SC_DEVICE_PICKER_CANCELED;
                        running = false;
                    }
                    break;
                case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
                    sc_picker_font_clear_cache(font);
                    dirty = true;
                    break;
                case SDL_EVENT_WINDOW_EXPOSED:
                case SDL_EVENT_WINDOW_FOCUS_GAINED:
                case SDL_EVENT_SYSTEM_THEME_CHANGED:
                    dirty = true;
                    break;
                case SDL_EVENT_MOUSE_MOTION: {
                    float mx = event.motion.x;
                    float my = event.motion.y;
                    int hit = hit_test_card(mx, my, task->count, card_w,
                                            list_h, scroll_y);
                    bool chov = point_in_rect(mx, my, cancel_rect);
                    if (hit != hovered_idx) {
                        hovered_idx = hit;
                        if (hit >= 0) {
                            selected_idx = (size_t) hit;
                        }
                        dirty = true;
                    }
                    if (chov != cancel_hovered) {
                        cancel_hovered = chov;
                        dirty = true;
                    }
                    bool want_pointer = (hit >= 0 || chov);
                    if (want_pointer != using_pointer) {
                        using_pointer = want_pointer;
                        if (want_pointer && pointer_cursor) {
                            SDL_SetCursor(pointer_cursor);
                        } else if (!want_pointer && default_cursor) {
                            SDL_SetCursor(default_cursor);
                        }
                    }
                    break;
                }
                case SDL_EVENT_WINDOW_MOUSE_LEAVE:
                    if (hovered_idx != -1 || cancel_hovered) {
                        hovered_idx = -1;
                        cancel_hovered = false;
                        dirty = true;
                    }
                    if (using_pointer && default_cursor) {
                        using_pointer = false;
                        SDL_SetCursor(default_cursor);
                    }
                    break;
                case SDL_EVENT_MOUSE_BUTTON_DOWN:
                    if (event.button.button == SDL_BUTTON_LEFT) {
                        float mx = event.button.x;
                        float my = event.button.y;
                        int hit = hit_test_card(mx, my, task->count, card_w,
                                                list_h, scroll_y);
                        if (hit >= 0) {
                            selected_idx = (size_t) hit;
                            pressed_idx = hit;
                            cancel_pressed = false;
                            dirty = true;
                        } else if (point_in_rect(mx, my, cancel_rect)) {
                            pressed_idx = -1;
                            cancel_pressed = true;
                            dirty = true;
                        }
                    }
                    break;
                case SDL_EVENT_MOUSE_BUTTON_UP:
                    if (event.button.button == SDL_BUTTON_LEFT) {
                        float mx = event.button.x;
                        float my = event.button.y;
                        int hit = hit_test_card(mx, my, task->count, card_w,
                                                list_h, scroll_y);
                        bool chov = point_in_rect(mx, my, cancel_rect);
                        if (pressed_idx >= 0 && hit == pressed_idx) {
                            *out_index = (size_t) hit;
                            result = SC_DEVICE_PICKER_SELECTED;
                            running = false;
                        } else if (cancel_pressed && chov) {
                            result = SC_DEVICE_PICKER_CANCELED;
                            running = false;
                        }
                        if (pressed_idx != -1 || cancel_pressed) {
                            pressed_idx = -1;
                            cancel_pressed = false;
                            dirty = true;
                        }
                    }
                    break;
                case SDL_EVENT_MOUSE_WHEEL:
                    if (max_scroll > 0.0f) {
                        float next =
                            clamp_scroll(scroll_y - event.wheel.y * 28.0f,
                                         max_scroll);
                        if (next != scroll_y) {
                            scroll_y = next;
                            dirty = true;
                        }
                    }
                    break;
                case SDL_EVENT_KEY_DOWN: {
                    SDL_Keycode key = event.key.key;
                    if (key == SDLK_ESCAPE) {
                        result = SC_DEVICE_PICKER_CANCELED;
                        running = false;
                    } else if (key == SDLK_RETURN || key == SDLK_KP_ENTER ||
                               key == SDLK_SPACE) {
                        *out_index = selected_idx;
                        result = SC_DEVICE_PICKER_SELECTED;
                        running = false;
                    } else if (key == SDLK_UP || key == SDLK_K) {
                        selected_idx = (selected_idx == 0)
                                           ? (task->count - 1)
                                           : (selected_idx - 1);
                        scroll_y = ensure_visible(selected_idx, scroll_y,
                                                  list_h, max_scroll);
                        dirty = true;
                    } else if (key == SDLK_DOWN || key == SDLK_J ||
                               key == SDLK_TAB) {
                        selected_idx = (selected_idx + 1) % task->count;
                        scroll_y = ensure_visible(selected_idx, scroll_y,
                                                  list_h, max_scroll);
                        dirty = true;
                    } else if (key >= SDLK_1 && key <= SDLK_9) {
                        size_t idx = (size_t) (key - SDLK_1);
                        if (idx < task->count) {
                            *out_index = idx;
                            result = SC_DEVICE_PICKER_SELECTED;
                            running = false;
                        }
                    } else if (key >= SDLK_KP_1 && key <= SDLK_KP_9) {
                        size_t idx = (size_t) (key - SDLK_KP_1);
                        if (idx < task->count) {
                            *out_index = idx;
                            result = SC_DEVICE_PICKER_SELECTED;
                            running = false;
                        }
                    }
                    break;
                }
                default:
                    break;
            }
        } while (running && SDL_PollEvent(&event));

        if (running && dirty) {
            render_picker(renderer, window, font, icon_tex, task, selected_idx,
                          hovered_idx, pressed_idx, cancel_hovered,
                          cancel_pressed, scroll_y, max_scroll, list_h,
                          footer_y, card_w);
            dirty = false;
        }
    }

    if (default_cursor) {
        SDL_SetCursor(default_cursor);
        SDL_DestroyCursor(default_cursor);
    }
    if (pointer_cursor) {
        SDL_DestroyCursor(pointer_cursor);
    }
    sc_picker_font_destroy(font);
    if (icon_tex) {
        SDL_DestroyTexture(icon_tex);
    }
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);

    // Flush picker window events so they do not leak to the main screen later
    SDL_PumpEvents();
    SDL_FlushEvents(SDL_EVENT_WINDOW_FIRST, SDL_EVENT_WINDOW_LAST);

    return result;
}

static void
show_picker_on_main_thread(void *userdata) {
    struct sc_device_picker_task *task = userdata;

    if (task->intr && sc_intr_is_interrupted(task->intr)) {
        task->result = SC_DEVICE_PICKER_CANCELED;
        return;
    }

    if (!SDL_WasInit(SDL_INIT_VIDEO)) {
        if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) {
            LOGW("Could not initialize SDL video: %s", SDL_GetError());
            task->result = SC_DEVICE_PICKER_ERROR;
            return;
        }
    }

    task->result = run_sdl_picker_window(task, &task->selected_index);
}

enum sc_device_picker_result
sc_device_picker_select(const char *title, const char *header,
                        const struct sc_device_picker_item *items,
                        size_t count, struct sc_intr *intr,
                        size_t *out_index) {
    assert(title);
    assert(header);
    assert(items);

    if (count == 0 || count > SC_DEVICE_PICKER_MAX_ITEMS) {
        return SC_DEVICE_PICKER_ERROR;
    }

    struct sc_device_picker_task task = {
        .title = title,
        .header = header,
        .items = items,
        .count = count,
        .intr = intr,
        .result = SC_DEVICE_PICKER_ERROR,
        .selected_index = 0,
    };

    if (sc_thread_is_main()) {
        show_picker_on_main_thread(&task);
    } else if (!sc_run_on_main_thread(show_picker_on_main_thread, &task,
                                      true)) {
        task.result = (intr && sc_intr_is_interrupted(intr))
                          ? SC_DEVICE_PICKER_CANCELED
                          : SC_DEVICE_PICKER_ERROR;
    }

    if (task.result == SC_DEVICE_PICKER_SELECTED && out_index) {
        *out_index = task.selected_index;
    }

    return task.result;
}
