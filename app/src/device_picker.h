#ifndef SC_DEVICE_PICKER_H
#define SC_DEVICE_PICKER_H

#include "common.h"

#include <stddef.h>

#include "util/intr.h"

#define SC_DEVICE_PICKER_MAX_ITEMS 16

enum sc_device_picker_result {
    SC_DEVICE_PICKER_SELECTED,
    SC_DEVICE_PICKER_CANCELED,
    SC_DEVICE_PICKER_ERROR,
};

struct sc_device_picker_item {
    const char *title;
    const char *subtitle;
};

enum sc_device_picker_result
sc_device_picker_select(const char *title, const char *header,
                        const struct sc_device_picker_item *items,
                        size_t count, struct sc_intr *intr,
                        size_t *out_index);

#endif
