#ifndef SC_PICKER_FONT_H
#define SC_PICKER_FONT_H

#include "common.h"

#include <stdbool.h>
#include <SDL3/SDL_pixels.h>
#include <SDL3/SDL_render.h>

struct sc_picker_font;

struct sc_picker_font *
sc_picker_font_create(void);

void
sc_picker_font_destroy(struct sc_picker_font *font);

void
sc_picker_font_clear_cache(struct sc_picker_font *font);

bool
sc_picker_font_measure(struct sc_picker_font *font, const char *utf8,
                       float px_size, bool bold, float *out_w, float *out_h);

bool
sc_picker_font_draw(struct sc_picker_font *font, SDL_Renderer *renderer,
                    float x_px, float y_px, float max_w_px, float px_size,
                    bool bold, SDL_Color color, const char *utf8);

#endif
