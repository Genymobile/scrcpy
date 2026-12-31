#ifndef SC_UHID_OUTPUT_H
#define SC_UHID_OUTPUT_H

#include "common.h"

#include <stddef.h>
#include <stdint.h>

struct sc_controller;
struct sc_keyboard_uhid;
struct sc_mouse_uhid;

/**
 * The communication with UHID devices is bidirectional.
 *
 * This component dispatches HID outputs and set-report requests to the
 * expected processor.
 */

struct sc_uhid_devices {
    struct sc_keyboard_uhid *keyboard;
    struct sc_mouse_uhid *mouse;
    struct sc_controller *controller;
};

void
sc_uhid_devices_init(struct sc_uhid_devices *devices,
                     struct sc_keyboard_uhid *keyboard,
                     struct sc_mouse_uhid *mouse,
                     struct sc_controller *controller);

void
sc_uhid_devices_process_hid_output(struct sc_uhid_devices *devices, uint16_t id,
                                   const uint8_t *data, size_t size);

void
sc_uhid_devices_process_set_report(struct sc_uhid_devices *devices,
                                   uint16_t id, uint32_t request_id,
                                   uint8_t report_id, uint8_t report_type,
                                   const uint8_t *data, size_t size);

#endif
