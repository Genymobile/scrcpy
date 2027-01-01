// Anchor the IME to the last click in the mirrored window.
#include <SDL3/SDL.h>
#include <commctrl.h>
#include <imm.h>
#include "shortcut_mod.h"

struct sc_windows_ime {
    SDL_Window *window;
    HWND hwnd;
    WCHAR high_surrogate;
    SDL_Rect area;
    int caret_height;
    float x;
    float y;
};

static void
sc_windows_ime_release_caret(struct sc_windows_ime *ime) {
    if (ime->caret_height) {
        DestroyCaret();
        ime->caret_height = 0;
    }
}

static void
sc_windows_ime_update_area(struct sc_windows_ime *ime) {
    int width, height;
    if (!SDL_GetWindowSize(ime->window, &width, &height)
            || width <= 0 || height <= 0) {
        return;
    }
    int line = SDL_min(height, SDL_max(24, height / 45));
    SDL_Rect area = {
        .x = SDL_clamp((int) (ime->x * width), 0, SDL_max(0, width - 4 * line)),
        .y = SDL_clamp((int) (ime->y * height) - line / 2, 0, height - line),
        .h = line,
    };
    area.w = width - area.x;
    ime->area = area;
    // Some input methods query the system caret directly. Keep it hidden
    // since Android already draws the visible caret in the video stream.
    if (GetFocus() == ime->hwnd) {
        if (ime->caret_height != line) {
            sc_windows_ime_release_caret(ime);
            if (CreateCaret(ime->hwnd, NULL, 1, line)) {
                ime->caret_height = line;
            }
        }
        if (ime->caret_height) {
            SetCaretPos(area.x, area.y);
        }
    }
    SDL_SetTextInputArea(ime->window, &area, 0);
}

// Recompute screen coordinates on demand so they follow window moves.
static bool
sc_windows_ime_query_position(struct sc_windows_ime *ime, IMECHARPOSITION *pos) {
    if (!pos || pos->dwSize < sizeof(*pos) || pos->dwCharPos != 0
            || !ime->area.h || GetFocus() != ime->hwnd) {
        return false;
    }
    POINT origin = {0};
    RECT client;
    if (!ClientToScreen(ime->hwnd, &origin) || !GetClientRect(ime->hwnd, &client)) {
        return false;
    }
    pos->pt.x = origin.x + ime->area.x;
    pos->pt.y = origin.y + ime->area.y;
    pos->cLineHeight = ime->area.h;
    OffsetRect(&client, origin.x, origin.y);
    pos->rcDocument = client;
    return true;
}

// Queue text alongside mouse and key events. The event loop takes ownership.
static bool
sc_windows_ime_enqueue(const WCHAR *result) {
    char *text = sc_str_from_wchars(result);
    if (!text || !sc_push_event_with_data(SC_EVENT_IME_COMMIT, text)) {
        free(text);
        return false;
    }
    return true;
}

// Only forward committed text. The IME handles composition and cancellation.
static bool
sc_windows_ime_result(HWND hwnd) {
    HIMC context = ImmGetContext(hwnd);
    if (!context) {
        return false;
    }
    bool queued = false;
    LONG size = ImmGetCompositionStringW(context, GCS_RESULTSTR, NULL, 0);
    if (size > 0 && size <= SC_CONTROL_MSG_CLIPBOARD_TEXT_MAX_LENGTH) {
        WCHAR *wide = malloc(size + sizeof(WCHAR));
        if (wide && ImmGetCompositionStringW(context, GCS_RESULTSTR, wide, size) == size) {
            wide[size / sizeof(WCHAR)] = 0;
            queued = sc_windows_ime_enqueue(wide);
        }
        free(wide);
    }
    ImmReleaseContext(hwnd, context);
    return queued;
}

static LRESULT CALLBACK
sc_windows_ime_proc(HWND hwnd, UINT msg, WPARAM key, LPARAM flags, UINT_PTR id, DWORD_PTR data) {
    struct sc_windows_ime *ime = (struct sc_windows_ime *) data;
    if (msg == WM_KILLFOCUS) {
        ime->high_surrogate = 0;
        sc_windows_ime_release_caret(ime);
    } else if (msg == WM_SETFOCUS || msg == WM_IME_STARTCOMPOSITION) {
        sc_windows_ime_update_area(ime);
    } else if (msg == WM_IME_REQUEST && key == IMR_QUERYCHARPOSITION
               && sc_windows_ime_query_position(ime, (IMECHARPOSITION *) flags)) {
        return TRUE;
    } else if (msg == WM_IME_COMPOSITION && (flags & GCS_RESULTSTR)
               && GetFocus() == hwnd && sc_windows_ime_result(hwnd)) {
        // Avoid duplicate WM_CHAR events but keep any new composition.
        flags &= ~(GCS_RESULTSTR | GCS_RESULTCLAUSE | GCS_RESULTREADSTR | GCS_RESULTREADCLAUSE);
        if (!flags) {
            return 0;
        }
    } else if (msg == WM_CHAR && key >= 128 && GetFocus() == hwnd) {
        // Handle input methods that send WM_CHAR, including surrogate pairs.
        if (IS_HIGH_SURROGATE(key)) {
            ime->high_surrogate = key;
            return 0;
        }
        WCHAR pair[] = {ime->high_surrogate, key, 0};
        ime->high_surrogate = 0;
        if (IS_LOW_SURROGATE(key)) {
            if (pair[0]) {
                sc_windows_ime_enqueue(pair);
            }
        } else {
            sc_windows_ime_enqueue(pair + 1);
        }
        return 0;
    }
    return DefSubclassProc(hwnd, msg, key, flags);
}

static void
sc_windows_ime_init(struct sc_windows_ime *ime, SDL_Window *window) {
    ime->window = window;
    ime->hwnd = SDL_GetPointerProperty(SDL_GetWindowProperties(window),
                                       SDL_PROP_WINDOW_WIN32_HWND_POINTER, NULL);
    if (!SetWindowSubclass(ime->hwnd, sc_windows_ime_proc, 1, (DWORD_PTR) ime)) {
        LOGW("Could not attach Windows IME");
        ime->window = NULL;
        return;
    }
    ime->x = .1f;
    ime->y = .1f;
    sc_windows_ime_update_area(ime);
}

static bool
sc_windows_ime_handle(struct sc_windows_ime *ime, struct sc_screen *screen, const SDL_Event *event) {
    if (event->type == SC_EVENT_IME_COMMIT) {
        char *text = event->user.data1;
        if (*text && strlen(text) <= SC_CONTROL_MSG_CLIPBOARD_TEXT_MAX_LENGTH
                && !screen->paused && !screen->im.disconnected && GetFocus() == ime->hwnd
                && !sc_shortcut_mods_is_shortcut_mod(screen->im.sdl_shortcut_mods,
                                                    sc_sdl_mod_normalize(SDL_GetModState()))) {
            // Reserve -1 for synchronous paste with temporary clipboard data.
            struct sc_control_msg msg = {
                .type = SC_CONTROL_MSG_TYPE_SET_CLIPBOARD,
                .set_clipboard = {.sequence = UINT64_MAX, .paste = true, .text = text},
            };
            if (sc_controller_push_msg(screen->controller, &msg)) {
                return true;
            }
            LOGW("Could not queue Windows IME commit");
        }
        free(text);
        return true;
    }
    if (event->type == SDL_EVENT_MOUSE_BUTTON_DOWN
            && event->button.button == SDL_BUTTON_LEFT) {
        int width, height;
        if (SDL_GetWindowSize(ime->window, &width, &height)
                && width > 0 && height > 0) {
            ime->x = SDL_clamp(event->button.x / width, 0.f, 1.f);
            ime->y = SDL_clamp(event->button.y / height, 0.f, 1.f);
            sc_windows_ime_update_area(ime);
        }
    } else if (event->type == SDL_EVENT_WINDOW_RESIZED
            || event->type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED
            || event->type == SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED
            || event->type == SDL_EVENT_WINDOW_FOCUS_GAINED) {
        sc_windows_ime_update_area(ime);
    }
    return false;
}

static void
sc_windows_ime_destroy(struct sc_windows_ime *ime) {
    if (ime->window) {
        sc_windows_ime_release_caret(ime);
        RemoveWindowSubclass(ime->hwnd, sc_windows_ime_proc, 1);
        SDL_Event event;
        while (sc_dequeue_event(SC_EVENT_IME_COMMIT, &event)) {
            free(event.user.data1);
        }
    }
}
