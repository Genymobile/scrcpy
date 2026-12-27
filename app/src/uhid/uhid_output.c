#include "uhid_output.h"

#include <inttypes.h>

#include "control_msg.h"
#include "controller.h"
#include "hid/hid_mouse.h"
#include "uhid/keyboard_uhid.h"
#include "uhid/mouse_uhid.h"
#include "util/log.h"

void
sc_uhid_devices_init(struct sc_uhid_devices *devices,
                     struct sc_keyboard_uhid *keyboard,
                     struct sc_mouse_uhid *mouse,
                     struct sc_controller *controller) {
    devices->keyboard = keyboard;
    devices->mouse = mouse;
    devices->controller = controller;
}

void
sc_uhid_devices_process_hid_output(struct sc_uhid_devices *devices, uint16_t id,
                                   const uint8_t *data, size_t size) {
    if (id == SC_HID_ID_KEYBOARD) {
        if (devices->keyboard) {
            sc_keyboard_uhid_process_hid_output(devices->keyboard, data, size);
        } else {
            LOGW("Unexpected keyboard HID output without UHID keyboard");
        }
    } else {
        LOGW("HID output ignored for id %" PRIu16, id);
    }
}

void
sc_uhid_devices_process_set_report(struct sc_uhid_devices *devices, uint16_t id,
                                   uint32_t request_id, uint8_t report_id,
                                   uint8_t report_type, const uint8_t *data,
                                   size_t size) {
    bool handled = false;
    if (id == SC_HID_ID_MOUSE) {
        if (devices->mouse) {
            handled = sc_hid_mouse_process_set_report(&devices->mouse->hid,
                                                      report_id, report_type,
                                                      data, size);
        } else {
            LOGW("Unexpected mouse HID set report without UHID mouse");
        }
    } else {
        LOGW("HID set report ignored for id %" PRIu16, id);
    }

    struct sc_control_msg msg;
    msg.type = SC_CONTROL_MSG_TYPE_UHID_SET_REPORT_REPLY;
    msg.uhid_set_report_reply.id = id;
    msg.uhid_set_report_reply.request_id = request_id;
    msg.uhid_set_report_reply.err = handled ? 0 : 1;

    if (!sc_controller_push_msg(devices->controller, &msg)) {
        LOGE("Could not push UHID_SET_REPORT_REPLY message");
    }
}
