#include "common.h"

#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "hid/hid_mouse.h"
#include "input_events.h"

// Bits of the first byte of a mouse HID input report
#define HID_BUTTON_LEFT (1 << 0)
#define HID_BUTTON_RIGHT (1 << 1)
#define HID_BUTTON_MIDDLE (1 << 2)

static void assert_input(const struct sc_hid_input *hid_input,
                         const uint8_t expected[static 5]) {
    assert(hid_input->hid_id == SC_HID_ID_MOUSE);
    assert(hid_input->size == 5);
    assert(!memcmp(hid_input->data, expected, 5));
}

static void test_motion(void) {
    struct sc_hid_mouse mouse;
    sc_hid_mouse_init(&mouse);

    struct sc_mouse_motion_event event = {
        .xrel = 12,
        .yrel = -300,
        .buttons_state = SC_MOUSE_BUTTON_LEFT,
    };

    struct sc_hid_input hid_input;
    bool ok = sc_hid_mouse_generate_input_from_motion(&mouse, &hid_input,
                                                      &event);
    assert(ok);

    const uint8_t expected[] = {HID_BUTTON_LEFT, 12, (uint8_t) -127, 0, 0};
    assert_input(&hid_input, expected);
}

static void test_motion_residual(void) {
    struct sc_hid_mouse mouse;
    sc_hid_mouse_init(&mouse);

    struct sc_mouse_motion_event event = {
        .xrel = 0.5f,
        .yrel = -1.25f,
    };

    int x = 0;
    int y = 0;
    for (int i = 0; i < 8; ++i) {
        struct sc_hid_input hid_input;
        bool ok = sc_hid_mouse_generate_input_from_motion(&mouse, &hid_input,
                                                          &event);
        assert(ok);
        x += (int8_t) hid_input.data[1];
        y += (int8_t) hid_input.data[2];
    }

    // The fractional parts must not be lost
    assert(x == 4);
    assert(y == -10);
}

static void test_motion_not_enough(void) {
    struct sc_hid_mouse mouse;
    sc_hid_mouse_init(&mouse);

    struct sc_mouse_motion_event event = {
        .xrel = 0.5f,
    };

    struct sc_hid_input hid_input;
    bool ok = sc_hid_mouse_generate_input_from_motion(&mouse, &hid_input,
                                                      &event);
    assert(!ok);

    ok = sc_hid_mouse_generate_input_from_motion(&mouse, &hid_input, &event);
    assert(ok);

    const uint8_t expected[] = {0, 1, 0, 0, 0};
    assert_input(&hid_input, expected);
}

static void test_click(void) {
    struct sc_mouse_click_event event = {
        .action = SC_ACTION_DOWN,
        .button = SC_MOUSE_BUTTON_MIDDLE,
        .buttons_state = SC_MOUSE_BUTTON_RIGHT | SC_MOUSE_BUTTON_MIDDLE,
    };

    struct sc_hid_input hid_input;
    sc_hid_mouse_generate_input_from_click(&hid_input, &event);

    const uint8_t expected[] = {
        HID_BUTTON_RIGHT | HID_BUTTON_MIDDLE, 0, 0, 0, 0,
    };
    assert_input(&hid_input, expected);
}

static void test_scroll(void) {
    struct sc_hid_mouse mouse;
    sc_hid_mouse_init(&mouse);

    struct sc_mouse_scroll_event event = {
        .hscroll = -2,
        .vscroll = 3,
    };

    struct sc_hid_input hid_input;
    bool ok = sc_hid_mouse_generate_input_from_scroll(&mouse, &hid_input,
                                                      &event);
    assert(ok);

    const uint8_t expected[] = {0, 0, 0, 3, (uint8_t) -2};
    assert_input(&hid_input, expected);
}

static void test_scroll_with_button_pressed(void) {
    struct sc_hid_mouse mouse;
    sc_hid_mouse_init(&mouse);

    struct sc_mouse_scroll_event event = {
        .vscroll = 1,
        .buttons_state = SC_MOUSE_BUTTON_LEFT,
    };

    struct sc_hid_input hid_input;
    bool ok = sc_hid_mouse_generate_input_from_scroll(&mouse, &hid_input,
                                                      &event);
    assert(ok);

    // The button must not be released by the scroll event
    const uint8_t expected[] = {HID_BUTTON_LEFT, 0, 0, 1, 0};
    assert_input(&hid_input, expected);
}

static void test_scroll_residual(void) {
    struct sc_hid_mouse mouse;
    sc_hid_mouse_init(&mouse);

    struct sc_mouse_scroll_event event = {
        .vscroll = 0.75f,
    };

    struct sc_hid_input hid_input;
    bool ok = sc_hid_mouse_generate_input_from_scroll(&mouse, &hid_input,
                                                      &event);
    assert(!ok); // not enough scrolling

    ok = sc_hid_mouse_generate_input_from_scroll(&mouse, &hid_input, &event);
    assert(ok);

    const uint8_t expected[] = {0, 0, 0, 1, 0};
    assert_input(&hid_input, expected);
}

int main(int argc, char *argv[]) {
    (void) argc;
    (void) argv;

    test_motion();
    test_motion_residual();
    test_motion_not_enough();
    test_click();
    test_scroll();
    test_scroll_with_button_pressed();
    test_scroll_residual();
    return 0;
}
