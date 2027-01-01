#include "picker_font.h"

#include <assert.h>
#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL3/SDL_iostream.h>
#include <SDL3/SDL_stdinc.h>

#include "util/env.h"
#include "util/log.h"

#define STBTT_ifloor(x)   ((int) SDL_floor(x))
#define STBTT_iceil(x)    ((int) SDL_ceil(x))
#define STBTT_sqrt(x)     SDL_sqrt(x)
#define STBTT_pow(x,y)    SDL_pow(x,y)
#define STBTT_fmod(x,y)   SDL_fmod(x,y)
#define STBTT_cos(x)      SDL_cos(x)
#define STBTT_acos(x)     SDL_acos(x)
#define STBTT_fabs(x)     SDL_fabs(x)
#define STBTT_malloc(x,u) ((void)(u), malloc(x))
#define STBTT_free(x,u)   ((void)(u), free(x))
#define STBTT_assert(x)   assert(x)
#define STBTT_strlen(x)   strlen(x)
#define STBTT_memcpy      memcpy
#define STBTT_memset      memset
#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION

#if defined(__clang__)
# pragma clang diagnostic push
# pragma clang diagnostic ignored "-Wunused-function"
# pragma clang diagnostic ignored "-Wsign-compare"
# pragma clang diagnostic ignored "-Wmissing-prototypes"
# pragma clang diagnostic ignored "-Wdouble-promotion"
# pragma clang diagnostic ignored "-Wimplicit-fallthrough"
#elif defined(__GNUC__)
# pragma GCC diagnostic push
# pragma GCC diagnostic ignored "-Wunused-function"
# pragma GCC diagnostic ignored "-Wsign-compare"
# pragma GCC diagnostic ignored "-Wmissing-prototypes"
# pragma GCC diagnostic ignored "-Wimplicit-fallthrough"
#endif

#include "third_party/stb_truetype.h"

#if defined(__clang__)
# pragma clang diagnostic pop
#elif defined(__GNUC__)
# pragma GCC diagnostic pop
#endif

#define SC_FONT_MAX_FILE_SIZE (64 * 1024 * 1024)
#define SC_FONT_CACHE_CAP 64
#define SC_FONT_MAX_GLYPHS 256

struct font_cache_entry {
    char *text;
    int px_size;
    int max_w;
    bool bold;
    SDL_Texture *tex;
    int w;
    int h;
};

struct sc_picker_font {
    unsigned char *regular_data;
    unsigned char *bold_data; // NULL when bold shares regular_data or is absent
    stbtt_fontinfo regular;
    stbtt_fontinfo bold;
    bool has_bold;

    struct font_cache_entry cache[SC_FONT_CACHE_CAP];
    size_t cache_count;
};

static unsigned char *
read_font_file(const char *path) {
    SDL_IOStream *io = SDL_IOFromFile(path, "rb");
    if (!io) {
        return NULL;
    }

    Sint64 sz = SDL_GetIOSize(io);
    if (sz <= 0 || sz > SC_FONT_MAX_FILE_SIZE) {
        SDL_CloseIO(io);
        return NULL;
    }

    unsigned char *buf = malloc((size_t) sz);
    if (!buf) {
        LOG_OOM();
        SDL_CloseIO(io);
        return NULL;
    }

    size_t read_n = SDL_ReadIO(io, buf, (size_t) sz);
    SDL_CloseIO(io);
    if (read_n != (size_t) sz) {
        free(buf);
        return NULL;
    }

    return buf;
}

static bool
validate_font_face(const stbtt_fontinfo *info) {
    int glyph = stbtt_FindGlyphIndex(info, 'A');
    if (!glyph) {
        return false;
    }
    float scale = stbtt_ScaleForPixelHeight(info, 24.0f);
    if (scale <= 0.0f) {
        return false;
    }
    int w = 0;
    int h = 0;
    unsigned char *bmp =
        stbtt_GetGlyphBitmap(info, 0.0f, scale, glyph, &w, &h, NULL, NULL);
    bool ok = bmp != NULL && w > 0 && h > 0;
    if (bmp) {
        stbtt_FreeBitmap(bmp, NULL);
    }
    return ok;
}

static bool
subfamily_matches_ascii(const stbtt_fontinfo *info, const char *target) {
    int len = 0;
    const char *raw =
        stbtt_GetFontNameString(info, &len, STBTT_PLATFORM_ID_MICROSOFT,
                                STBTT_MS_EID_UNICODE_BMP,
                                STBTT_MS_LANG_ENGLISH, 2);
    if (!raw || len <= 0) {
        return false;
    }

    char buf[64];
    int k = 0;
    for (int i = 1; i < len && k < (int) sizeof(buf) - 1; i += 2) {
        buf[k++] = (char) tolower((unsigned char) raw[i]);
    }
    buf[k] = '\0';
    return strcmp(buf, target) == 0;
}

static bool
init_face_from_buffer(const unsigned char *data, const char *preferred_sub,
                      const char *fallback_sub, bool allow_index_zero,
                      stbtt_fontinfo *out_info) {
    int count = stbtt_GetNumberOfFonts(data);
    if (count <= 0) {
        return false;
    }
    if (count > 32) {
        count = 32;
    }

    if (preferred_sub) {
        for (int i = 0; i < count; ++i) {
            int offset = stbtt_GetFontOffsetForIndex(data, i);
            if (offset < 0) {
                continue;
            }
            stbtt_fontinfo candidate;
            if (stbtt_InitFont(&candidate, data, offset) &&
                subfamily_matches_ascii(&candidate, preferred_sub) &&
                validate_font_face(&candidate)) {
                *out_info = candidate;
                return true;
            }
        }
    }

    if (fallback_sub) {
        for (int i = 0; i < count; ++i) {
            int offset = stbtt_GetFontOffsetForIndex(data, i);
            if (offset < 0) {
                continue;
            }
            stbtt_fontinfo candidate;
            if (stbtt_InitFont(&candidate, data, offset) &&
                subfamily_matches_ascii(&candidate, fallback_sub) &&
                validate_font_face(&candidate)) {
                *out_info = candidate;
                return true;
            }
        }
    }

    if (allow_index_zero) {
        int offset = stbtt_GetFontOffsetForIndex(data, 0);
        if (offset >= 0 && stbtt_InitFont(out_info, data, offset) &&
            validate_font_face(out_info)) {
            return true;
        }
    }

    return false;
}

static bool
try_load_font_pair(struct sc_picker_font *font, const char *regular_path,
                   const char *bold_path) {
    unsigned char *reg_data = read_font_file(regular_path);
    if (!reg_data) {
        return false;
    }

    if (!init_face_from_buffer(reg_data, "regular", NULL, true,
                               &font->regular)) {
        free(reg_data);
        return false;
    }

    font->regular_data = reg_data;
    font->has_bold = false;

    // First try finding a bold/semibold/medium face inside the same TTC
    if (stbtt_GetNumberOfFonts(reg_data) > 1) {
        if (init_face_from_buffer(reg_data, "bold", "semibold", false,
                                  &font->bold) ||
            init_face_from_buffer(reg_data, "medium", NULL, false,
                                  &font->bold)) {
            font->has_bold = true;
        }
    }

    // Otherwise try a separate bold font file if provided
    if (!font->has_bold && bold_path) {
        unsigned char *bold_data = read_font_file(bold_path);
        if (bold_data) {
            if (init_face_from_buffer(bold_data, "bold", NULL, true,
                                      &font->bold)) {
                font->bold_data = bold_data;
                font->has_bold = true;
            } else {
                free(bold_data);
            }
        }
    }

    LOGD("Loaded picker font: %s (bold=%s)", regular_path,
         font->has_bold ? "yes" : "no");
    return true;
}

struct sc_picker_font *
sc_picker_font_create(void) {
    struct sc_picker_font *font = calloc(1, sizeof(*font));
    if (!font) {
        LOG_OOM();
        return NULL;
    }

    char *env_font = sc_get_env("SCRCPY_FONT_PATH");
    if (env_font) {
        bool loaded = env_font[0] && try_load_font_pair(font, env_font, NULL);
        free(env_font);
        if (loaded) {
            return font;
        }
    }

#if defined(__APPLE__)
    static const struct {
        const char *regular;
        const char *bold;
    } candidates[] = {
        {"/System/Library/Fonts/HelveticaNeue.ttc", NULL},
        {"/System/Library/Fonts/Helvetica.ttc", NULL},
        {"/System/Library/Fonts/SFNS.ttf", NULL},
        {"/System/Library/Fonts/Supplemental/Arial.ttf",
         "/System/Library/Fonts/Supplemental/Arial Bold.ttf"},
        {"/System/Library/Fonts/Hiragino Sans GB.ttc", NULL},
    };
    for (size_t i = 0; i < ARRAY_LEN(candidates); ++i) {
        if (try_load_font_pair(font, candidates[i].regular,
                               candidates[i].bold)) {
            return font;
        }
    }
#elif defined(_WIN32)
    char *windir_env = sc_get_env("WINDIR");
    const char *windir =
        (windir_env && windir_env[0]) ? windir_env : "C:\\Windows";
    static const struct {
        const char *regular;
        const char *bold;
    } candidates[] = {
        {"segoeui.ttf", "segoeuib.ttf"},
        {"arial.ttf", "arialbd.ttf"},
        {"tahoma.ttf", "tahomabd.ttf"},
        {"msyh.ttc", "msyhbd.ttc"},
    };
    for (size_t i = 0; i < ARRAY_LEN(candidates); ++i) {
        char reg_path[512];
        char bold_path[512];
        int r1 = snprintf(reg_path, sizeof(reg_path), "%s\\Fonts\\%s", windir,
                          candidates[i].regular);
        int r2 = snprintf(bold_path, sizeof(bold_path), "%s\\Fonts\\%s", windir,
                          candidates[i].bold);
        if (r1 > 0 && (size_t) r1 < sizeof(reg_path)) {
            const char *bp = (r2 > 0 && (size_t) r2 < sizeof(bold_path))
                                 ? bold_path
                                 : NULL;
            if (try_load_font_pair(font, reg_path, bp)) {
                free(windir_env);
                return font;
            }
        }
    }
    free(windir_env);
#else
    static const struct {
        const char *regular;
        const char *bold;
    } candidates[] = {
        {"/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
         "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf"},
        {"/usr/share/fonts/TTF/DejaVuSans.ttf",
         "/usr/share/fonts/TTF/DejaVuSans-Bold.ttf"},
        {"/usr/share/fonts/dejavu-sans-fonts/DejaVuSans.ttf",
         "/usr/share/fonts/dejavu-sans-fonts/DejaVuSans-Bold.ttf"},
        {"/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
         "/usr/share/fonts/truetype/liberation/LiberationSans-Bold.ttf"},
        {"/usr/share/fonts/liberation-sans/LiberationSans-Regular.ttf",
         "/usr/share/fonts/liberation-sans/LiberationSans-Bold.ttf"},
        {"/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf",
         "/usr/share/fonts/truetype/noto/NotoSans-Bold.ttf"},
        {"/usr/share/fonts/noto/NotoSans-Regular.ttf",
         "/usr/share/fonts/noto/NotoSans-Bold.ttf"},
        {"/usr/share/fonts/truetype/ubuntu/Ubuntu-R.ttf",
         "/usr/share/fonts/truetype/ubuntu/Ubuntu-B.ttf"},
        {"/usr/share/fonts/gnu-free/FreeSans.ttf",
         "/usr/share/fonts/gnu-free/FreeSansBold.ttf"},
    };
    for (size_t i = 0; i < ARRAY_LEN(candidates); ++i) {
        if (try_load_font_pair(font, candidates[i].regular,
                               candidates[i].bold)) {
            return font;
        }
    }
#endif

    LOGD("No system TrueType font found; falling back to SDL debug font");
    free(font);
    return NULL;
}

void
sc_picker_font_clear_cache(struct sc_picker_font *font) {
    if (!font) {
        return;
    }
    for (size_t i = 0; i < font->cache_count; ++i) {
        free(font->cache[i].text);
        if (font->cache[i].tex) {
            SDL_DestroyTexture(font->cache[i].tex);
        }
    }
    font->cache_count = 0;
}

void
sc_picker_font_destroy(struct sc_picker_font *font) {
    if (!font) {
        return;
    }
    sc_picker_font_clear_cache(font);
    free(font->bold_data);
    free(font->regular_data);
    free(font);
}

static uint32_t
utf8_next(const char **p) {
    const unsigned char *s = (const unsigned char *) *p;
    if (!s[0]) {
        return 0;
    }
    if (s[0] < 0x80) {
        *p += 1;
        return s[0];
    }
    if ((s[0] & 0xE0) == 0xC0 && (s[1] & 0xC0) == 0x80) {
        uint32_t cp = ((uint32_t)(s[0] & 0x1F) << 6) | (uint32_t)(s[1] & 0x3F);
        *p += 2;
        return cp;
    }
    if ((s[0] & 0xF0) == 0xE0 && (s[1] & 0xC0) == 0x80 &&
        (s[2] & 0xC0) == 0x80) {
        uint32_t cp = ((uint32_t)(s[0] & 0x0F) << 12) |
                      ((uint32_t)(s[1] & 0x3F) << 6) |
                      (uint32_t)(s[2] & 0x3F);
        *p += 3;
        return cp;
    }
    if ((s[0] & 0xF8) == 0xF0 && (s[1] & 0xC0) == 0x80 &&
        (s[2] & 0xC0) == 0x80 && (s[3] & 0xC0) == 0x80) {
        uint32_t cp = ((uint32_t)(s[0] & 0x07) << 18) |
                      ((uint32_t)(s[1] & 0x3F) << 12) |
                      ((uint32_t)(s[2] & 0x3F) << 6) |
                      (uint32_t)(s[3] & 0x3F);
        *p += 4;
        return cp;
    }
    *p += 1;
    return '?';
}

static const stbtt_fontinfo *
get_face(const struct sc_picker_font *font, bool bold) {
    return (bold && font->has_bold) ? &font->bold : &font->regular;
}

static size_t
layout_glyphs(const stbtt_fontinfo *info, float scale, const char *utf8,
              float max_w_px, int *glyphs, float *positions,
              float *out_total_w) {
    size_t count = 0;
    const char *p = utf8;
    while (*p && count < SC_FONT_MAX_GLYPHS) {
        uint32_t cp = utf8_next(&p);
        int g = stbtt_FindGlyphIndex(info, (int) cp);
        if (!g && cp != ' ') {
            g = stbtt_FindGlyphIndex(info, '?');
        }
        glyphs[count++] = g;
    }

    float x = 0.0f;
    for (size_t i = 0; i < count; ++i) {
        positions[i] = x;
        int adv = 0;
        int lsb = 0;
        stbtt_GetGlyphHMetrics(info, glyphs[i], &adv, &lsb);
        x += (float) adv * scale;
        if (i + 1 < count) {
            x += (float) stbtt_GetGlyphKernAdvance(info, glyphs[i],
                                                   glyphs[i + 1]) * scale;
        }
    }

    if (max_w_px > 0.0f && x > max_w_px && count > 0) {
        int dot = stbtt_FindGlyphIndex(info, '.');
        int dot_adv = 0;
        int dot_lsb = 0;
        stbtt_GetGlyphHMetrics(info, dot, &dot_adv, &dot_lsb);
        float dot_w = (float) dot_adv * scale;
        float ell_w = dot_w * 3.0f;

        size_t keep = count;
        while (keep > 0) {
            float end_x = positions[keep - 1];
            int adv = 0;
            int lsb = 0;
            stbtt_GetGlyphHMetrics(info, glyphs[keep - 1], &adv, &lsb);
            end_x += (float) adv * scale;
            if (end_x + ell_w <= max_w_px) {
                break;
            }
            --keep;
        }

        count = keep;
        if (count + 3 <= SC_FONT_MAX_GLYPHS && ell_w <= max_w_px) {
            glyphs[count++] = dot;
            glyphs[count++] = dot;
            glyphs[count++] = dot;
        }

        x = 0.0f;
        for (size_t i = 0; i < count; ++i) {
            positions[i] = x;
            int adv = 0;
            int lsb = 0;
            stbtt_GetGlyphHMetrics(info, glyphs[i], &adv, &lsb);
            x += (float) adv * scale;
            if (i + 1 < count) {
                x += (float) stbtt_GetGlyphKernAdvance(info, glyphs[i],
                                                       glyphs[i + 1]) * scale;
            }
        }
    }

    if (out_total_w) {
        *out_total_w = x;
    }
    return count;
}

bool
sc_picker_font_measure(struct sc_picker_font *font, const char *utf8,
                       float px_size, bool bold, float *out_w, float *out_h) {
    if (!font || !utf8 || px_size <= 0.0f) {
        return false;
    }

    const stbtt_fontinfo *info = get_face(font, bold);
    float scale = stbtt_ScaleForPixelHeight(info, px_size);
    int ascent = 0;
    int descent = 0;
    int line_gap = 0;
    stbtt_GetFontVMetrics(info, &ascent, &descent, &line_gap);

    int glyphs[SC_FONT_MAX_GLYPHS];
    float positions[SC_FONT_MAX_GLYPHS];
    float total_w = 0.0f;
    layout_glyphs(info, scale, utf8, 0.0f, glyphs, positions, &total_w);

    if (out_w) {
        *out_w = total_w;
    }
    if (out_h) {
        *out_h = (float) (ascent - descent) * scale;
    }
    return true;
}

static struct font_cache_entry *
get_or_render_entry(struct sc_picker_font *font, SDL_Renderer *renderer,
                    const char *utf8, float px_size, float max_w_px,
                    bool bold) {
    int px_key = (int) SDL_lroundf(px_size);
    int max_w_key = (max_w_px > 0.0f) ? (int) SDL_lroundf(max_w_px) : 0;

    for (size_t i = 0; i < font->cache_count; ++i) {
        struct font_cache_entry *e = &font->cache[i];
        if (e->px_size == px_key && e->max_w == max_w_key && e->bold == bold &&
            strcmp(e->text, utf8) == 0) {
            return e;
        }
    }

    if (font->cache_count >= SC_FONT_CACHE_CAP) {
        sc_picker_font_clear_cache(font);
    }

    const stbtt_fontinfo *info = get_face(font, bold);
    float scale = stbtt_ScaleForPixelHeight(info, px_size);
    int ascent = 0;
    int descent = 0;
    int line_gap = 0;
    stbtt_GetFontVMetrics(info, &ascent, &descent, &line_gap);

    int glyphs[SC_FONT_MAX_GLYPHS];
    float positions[SC_FONT_MAX_GLYPHS];
    float total_w = 0.0f;
    size_t count = layout_glyphs(info, scale, utf8, max_w_px, glyphs, positions,
                                 &total_w);

    int tex_w = (int) SDL_ceilf(total_w) + 4;
    int tex_h = (int) SDL_ceilf((float) (ascent - descent) * scale) + 4;
    if (tex_w < 1) {
        tex_w = 1;
    }
    if (tex_h < 1) {
        tex_h = 1;
    }

    unsigned char *alpha = calloc((size_t) tex_w * (size_t) tex_h, 1);
    if (!alpha) {
        LOG_OOM();
        return NULL;
    }

    int baseline = (int) SDL_lroundf((float) ascent * scale) + 2;
    unsigned char *scratch = NULL;
    size_t scratch_cap = 0;

    for (size_t i = 0; i < count; ++i) {
        float x = positions[i] + 2.0f;
        float x_floor = SDL_floorf(x);
        float shift_x = x - x_floor;

        int ix0 = 0;
        int iy0 = 0;
        int ix1 = 0;
        int iy1 = 0;
        stbtt_GetGlyphBitmapBoxSubpixel(info, glyphs[i], scale, scale, shift_x,
                                        0.0f, &ix0, &iy0, &ix1, &iy1);
        int gw = ix1 - ix0;
        int gh = iy1 - iy0;
        if (gw <= 0 || gh <= 0) {
            continue;
        }

        size_t need = (size_t) gw * (size_t) gh;
        if (need > scratch_cap) {
            unsigned char *tmp = realloc(scratch, need);
            if (!tmp) {
                LOG_OOM();
                free(scratch);
                free(alpha);
                return NULL;
            }
            scratch = tmp;
            scratch_cap = need;
        }

        stbtt_MakeGlyphBitmapSubpixel(info, scratch, gw, gh, gw, scale, scale,
                                      shift_x, 0.0f, glyphs[i]);

        int dst_x0 = (int) x_floor + ix0;
        int dst_y0 = baseline + iy0;
        for (int gy = 0; gy < gh; ++gy) {
            int dy = dst_y0 + gy;
            if (dy < 0 || dy >= tex_h) {
                continue;
            }
            for (int gx = 0; gx < gw; ++gx) {
                int dx = dst_x0 + gx;
                if (dx < 0 || dx >= tex_w) {
                    continue;
                }
                unsigned cov = scratch[(size_t) gy * (size_t) gw + (size_t) gx];
                unsigned char *dst = &alpha[(size_t) dy * (size_t) tex_w +
                                            (size_t) dx];
                unsigned sum = (unsigned) *dst + cov;
                *dst = (unsigned char) (sum > 255 ? 255 : sum);
            }
        }
    }

    free(scratch);

    size_t pixel_count = (size_t) tex_w * (size_t) tex_h;
    uint8_t *rgba = malloc(pixel_count * 4);
    if (!rgba) {
        LOG_OOM();
        free(alpha);
        return NULL;
    }

    for (size_t i = 0; i < pixel_count; ++i) {
        rgba[i * 4 + 0] = 255;
        rgba[i * 4 + 1] = 255;
        rgba[i * 4 + 2] = 255;
        rgba[i * 4 + 3] = alpha[i];
    }
    free(alpha);

    SDL_Texture *tex =
        SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32,
                          SDL_TEXTUREACCESS_STATIC, tex_w, tex_h);
    if (!tex) {
        free(rgba);
        return NULL;
    }

    bool ok = SDL_UpdateTexture(tex, NULL, rgba, tex_w * 4);
    free(rgba);
    if (!ok) {
        SDL_DestroyTexture(tex);
        return NULL;
    }

    SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
    SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_NEAREST);

    char *text_copy = strdup(utf8);
    if (!text_copy) {
        LOG_OOM();
        SDL_DestroyTexture(tex);
        return NULL;
    }

    struct font_cache_entry *entry = &font->cache[font->cache_count++];
    entry->text = text_copy;
    entry->px_size = px_key;
    entry->max_w = max_w_key;
    entry->bold = bold;
    entry->tex = tex;
    entry->w = tex_w;
    entry->h = tex_h;
    return entry;
}

bool
sc_picker_font_draw(struct sc_picker_font *font, SDL_Renderer *renderer,
                    float x_px, float y_px, float max_w_px, float px_size,
                    bool bold, SDL_Color color, const char *utf8) {
    if (!font || !renderer || !utf8 || !utf8[0] || px_size <= 0.0f) {
        return false;
    }

    struct font_cache_entry *entry =
        get_or_render_entry(font, renderer, utf8, px_size, max_w_px, bold);
    if (!entry) {
        return false;
    }

    SDL_SetTextureColorMod(entry->tex, color.r, color.g, color.b);
    SDL_SetTextureAlphaMod(entry->tex, color.a);

    SDL_FRect dst = {
        .x = SDL_floorf(x_px - 2.0f),
        .y = SDL_floorf(y_px - 2.0f),
        .w = (float) entry->w,
        .h = (float) entry->h,
    };
    SDL_SetRenderScale(renderer, 1.0f, 1.0f);
    return SDL_RenderTexture(renderer, entry->tex, NULL, &dst);
}
