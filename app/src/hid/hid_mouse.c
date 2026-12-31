#include "hid_mouse.h"

#include <stdint.h>

#define SC_HID_MOUSE_INPUT_REPORT_ID 1
#define SC_HID_MOUSE_FEATURE_REPORT_ID 2
#define SC_HID_MOUSE_WHEEL_RESOLUTION_MULTIPLIER 100

// Linux enum uhid_report_type (include/uapi/linux/uhid.h)
#define SC_HID_MOUSE_REPORT_TYPE_FEATURE 0

// 1 byte for report ID, 1 byte for buttons + padding, 1 byte for X position,
// 1 byte for Y position, 1 byte for wheel motion, 1 byte for horizontal
// scrolling
#define SC_HID_MOUSE_INPUT_SIZE 6

/**
 * Mouse descriptor from the specification:
 * <https://www.usb.org/document-library/device-class-definition-hid-111>
 *
 * Appendix E (p71): §E.10 Report Descriptor (Mouse)
 *
 * The usage tags (like Wheel) are listed in "HID Usage Tables":
 * <https://www.usb.org/document-library/hid-usage-tables-15>
 * §4 Generic Desktop Page (0x01) (p32)
 */
static const uint8_t SC_HID_MOUSE_REPORT_DESC[] = {
    // Usage Page (Generic Desktop)
    0x05, 0x01,
    // Usage (Mouse)
    0x09, 0x02,

    // Collection (Application)
    0xA1, 0x01,

    // Usage (Pointer)
    0x09, 0x01,

    // Collection (Physical)
    0xA1, 0x00,

    // Report ID (1)
    0x85, SC_HID_MOUSE_INPUT_REPORT_ID,

    // Usage Page (Buttons)
    0x05, 0x09,

    // Usage Minimum (1)
    0x19, 0x01,
    // Usage Maximum (5)
    0x29, 0x05,
    // Logical Minimum (0)
    0x15, 0x00,
    // Logical Maximum (1)
    0x25, 0x01,
    // Report Count (5)
    0x95, 0x05,
    // Report Size (1)
    0x75, 0x01,
    // Input (Data, Variable, Absolute): 5 buttons bits
    0x81, 0x02,

    // Report Count (1)
    0x95, 0x01,
    // Report Size (3)
    0x75, 0x03,
    // Input (Constant): 3 bits padding
    0x81, 0x01,

    // Usage Page (Generic Desktop)
    0x05, 0x01,
    // Usage (X)
    0x09, 0x30,
    // Usage (Y)
    0x09, 0x31,
    // Logical Minimum (-127)
    0x15, 0x81,
    // Logical Maximum (127)
    0x25, 0x7F,
    // Report Size (8)
    0x75, 0x08,
    // Report Count (2)
    0x95, 0x02,
    // Input (Data, Variable, Relative): 2 position bytes (X, Y)
    0x81, 0x06,

    // Collection (Logical)
    0xA1, 0x02,

    // Usage (Wheel)
    0x09, 0x38,
    // Logical Minimum (-127)
    0x15, 0x81,
    // Logical Maximum (127)
    0x25, 0x7F,
    // Report Size (8)
    0x75, 0x08,
    // Report Count (1)
    0x95, 0x01,
    // Input (Data, Variable, Relative): 1 byte (Wheel)
    0x81, 0x06,

    // Usage Page (Consumer Page)
    0x05, 0x0C,
    // Usage (AC Pan)
    0x0A, 0x38, 0x02,
    // Logical Minimum (-127)
    0x15, 0x81,
    // Logical Maximum (127)
    0x25, 0x7F,
    // Report Size (8)
    0x75, 0x08,
    // Report Count (1)
    0x95, 0x01,
    // Input (Data, Variable, Relative): 1 byte (AC Pan)
    0x81, 0x06,

    // Report ID (2)
    0x85, SC_HID_MOUSE_FEATURE_REPORT_ID,
    // Usage Page (Generic Desktop)
    0x05, 0x01,
    // Usage (Resolution Multiplier)
    0x09, 0x48,
    // Logical Minimum (0)
    0x15, 0x00,
    // Logical Maximum (1)
    0x25, 0x01,
    // Physical Minimum (1)
    0x35, 0x01,
    // Physical Maximum (100)
    0x45, SC_HID_MOUSE_WHEEL_RESOLUTION_MULTIPLIER,
    // Report Size (2)
    0x75, 0x02,
    // Report Count (1)
    0x95, 0x01,
    // Feature (Data, Variable, Absolute)
    0xB1, 0x02,

    // Physical Minimum (0)
    0x35, 0x00,
    // Physical Maximum (0)
    0x45, 0x00,
    // Report Size (6)
    0x75, 0x06,
    // Report Count (1)
    0x95, 0x01,
    // Feature (Constant)
    0xB1, 0x01,

    // End Collection
    0xC0,

    // End Collection
    0xC0,

    // End Collection
    0xC0,
};

/**
 * A mouse HID input report is 6 bytes long:
 *
 *  - byte 0: report ID (1)
 *  - byte 1: buttons state
 *  - byte 2: relative x motion (signed byte from -127 to 127)
 *  - byte 3: relative y motion (signed byte from -127 to 127)
 *  - byte 4: wheel motion (signed byte, in 1/100 wheel notch units when
 *    high-resolution scrolling is enabled, or whole wheel notches otherwise)
 *  - byte 5: horizontal scrolling (signed byte, in 1/100 wheel notch units
 *    when high-resolution scrolling is enabled, or whole wheel notches
 *    otherwise)
 *
 *                   7 6 5 4 3 2 1 0
 *                  +---------------+
 *         byte 0:  |0 0 0 0 0 0 0 1| report ID
 *                  +---------------+
 *         byte 1:  |0 0 0 . . . . .| buttons state
 *                  +---------------+
 *                         ^ ^ ^ ^ ^
 *                         | | | | `- left button
 *                         | | | `--- right button
 *                         | | `----- middle button
 *                         | `------- button 4
 *                         `--------- button 5
 *
 *                  +---------------+
 *         byte 2:  |. . . . . . . .| relative x motion
 *                  +---------------+
 *         byte 3:  |. . . . . . . .| relative y motion
 *                  +---------------+
 *         byte 4:  |. . . . . . . .| wheel motion
 *                  +---------------+
 *         byte 5:  |. . . . . . . .| horizontal scrolling
 *                  +---------------+
 *
 * As an example, here is the report for a motion of (x=5, y=-4) with left
 * button pressed:
 *
 *                  +---------------+
 *                  |0 0 0 0 0 0 0 1| report ID
 *                  +---------------+
 *                  |0 0 0 0 0 0 0 1| left button pressed
 *                  +---------------+
 *                  |0 0 0 0 0 1 0 1| horizontal motion (x = 5)
 *                  +---------------+
 *                  |1 1 1 1 1 1 0 0| relative y motion (y = -4)
 *                  +---------------+
 *                  |0 0 0 0 0 0 0 0| wheel motion
 *                  +---------------+
 *                  |0 0 0 0 0 0 0 0| horizontal scrolling
 *                  +---------------+
 */

static void
sc_hid_mouse_input_init(struct sc_hid_input *hid_input) {
    hid_input->hid_id = SC_HID_ID_MOUSE;
    hid_input->size = SC_HID_MOUSE_INPUT_SIZE;
    // Leave ->data uninitialized, it will be fully initialized by callers
}

static uint8_t
sc_hid_buttons_from_buttons_state(uint8_t buttons_state) {
    uint8_t c = 0;
    if (buttons_state & SC_MOUSE_BUTTON_LEFT) {
        c |= 1 << 0;
    }
    if (buttons_state & SC_MOUSE_BUTTON_RIGHT) {
        c |= 1 << 1;
    }
    if (buttons_state & SC_MOUSE_BUTTON_MIDDLE) {
        c |= 1 << 2;
    }
    if (buttons_state & SC_MOUSE_BUTTON_X1) {
        c |= 1 << 3;
    }
    if (buttons_state & SC_MOUSE_BUTTON_X2) {
        c |= 1 << 4;
    }
    return c;
}

void
sc_hid_mouse_init(struct sc_hid_mouse *hid) {
    hid->high_resolution = false;
    hid->residual_hscroll = 0;
    hid->residual_vscroll = 0;
}

void
sc_hid_mouse_generate_input_from_motion(struct sc_hid_input *hid_input,
                                    const struct sc_mouse_motion_event *event) {
    sc_hid_mouse_input_init(hid_input);

    uint8_t *data = hid_input->data;
    data[0] = SC_HID_MOUSE_INPUT_REPORT_ID;
    data[1] = sc_hid_buttons_from_buttons_state(event->buttons_state);
    data[2] = CLAMP(event->xrel, -127, 127);
    data[3] = CLAMP(event->yrel, -127, 127);
    data[4] = 0; // no vertical scrolling
    data[5] = 0; // no horizontal scrolling
}

void
sc_hid_mouse_generate_input_from_click(struct sc_hid_input *hid_input,
                                     const struct sc_mouse_click_event *event) {
    sc_hid_mouse_input_init(hid_input);

    uint8_t *data = hid_input->data;
    data[0] = SC_HID_MOUSE_INPUT_REPORT_ID;
    data[1] = sc_hid_buttons_from_buttons_state(event->buttons_state);
    data[2] = 0; // no x motion
    data[3] = 0; // no y motion
    data[4] = 0; // no vertical scrolling
    data[5] = 0; // no horizontal scrolling
}

static int8_t
sc_hid_mouse_scroll_to_input_value(float scroll) {
    float value = scroll * SC_HID_MOUSE_WHEEL_RESOLUTION_MULTIPLIER;
    value = CLAMP(value, -127, 127);

    // Round to nearest integer
    int rounded = value;
    if (value - rounded >= 0.5f) {
        ++rounded;
    } else if (value - rounded < -0.5f) {
        --rounded;
    }
    return (int8_t) rounded;
}

static int8_t
sc_hid_mouse_accumulate_scroll(float *remainder, float delta) {
    if (delta == 0) {
        return 0;
    }
    if (*remainder != 0 && ((*remainder < 0) != (delta < 0))) {
        *remainder = 0;
    }
    float total = *remainder + delta;
    total = CLAMP(total, -127, 127);
    int8_t whole = (int8_t) total; // truncate towards 0
    *remainder = total - whole;
    return whole;
}

bool
sc_hid_mouse_generate_input_from_scroll(struct sc_hid_mouse *hid,
                                        struct sc_hid_input *hid_input,
                                    const struct sc_mouse_scroll_event *event) {
    sc_hid_mouse_input_init(hid_input);

    int8_t hscroll;
    int8_t vscroll;
    if (hid->high_resolution) {
        hscroll = sc_hid_mouse_scroll_to_input_value(event->hscroll);
        vscroll = sc_hid_mouse_scroll_to_input_value(event->vscroll);
    } else {
        hscroll = sc_hid_mouse_accumulate_scroll(&hid->residual_hscroll,
                                                 event->hscroll);
        vscroll = sc_hid_mouse_accumulate_scroll(&hid->residual_vscroll,
                                                 event->vscroll);
    }

    if (!hscroll && !vscroll) {
        // Not enough scrolling to inject a scroll event
        return false;
    }

    uint8_t *data = hid_input->data;
    data[0] = SC_HID_MOUSE_INPUT_REPORT_ID;
    data[1] = 0; // buttons state irrelevant (and unknown)
    data[2] = 0; // no x motion
    data[3] = 0; // no y motion
    data[4] = vscroll;
    data[5] = hscroll;
    return true;
}

bool
sc_hid_mouse_process_set_report(struct sc_hid_mouse *hid,
                                uint8_t report_id, uint8_t report_type,
                                const uint8_t *data, size_t size) {
    if (report_type != SC_HID_MOUSE_REPORT_TYPE_FEATURE
            || report_id != SC_HID_MOUSE_FEATURE_REPORT_ID) {
        return false;
    }

    uint8_t value;
    if (size >= 2 && data[0] == SC_HID_MOUSE_FEATURE_REPORT_ID) {
        value = data[1];
    } else if (size == 1) {
        value = data[0];
    } else {
        return false;
    }

    if (value != 0 && value != 1) {
        return false;
    }

    bool high_resolution = value == 1;
    if (high_resolution != hid->high_resolution) {
        hid->high_resolution = high_resolution;
        hid->residual_hscroll = 0;
        hid->residual_vscroll = 0;
    }
    return true;
}

void sc_hid_mouse_generate_open(struct sc_hid_open *hid_open) {
    hid_open->hid_id = SC_HID_ID_MOUSE;
    hid_open->report_desc = SC_HID_MOUSE_REPORT_DESC;
    hid_open->report_desc_size = sizeof(SC_HID_MOUSE_REPORT_DESC);
}

void sc_hid_mouse_generate_close(struct sc_hid_close *hid_close) {
    hid_close->hid_id = SC_HID_ID_MOUSE;
}
