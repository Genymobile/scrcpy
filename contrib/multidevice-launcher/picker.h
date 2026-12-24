#ifndef SCRCPY_PICKER_H
#define SCRCPY_PICKER_H

#include "core.h"

typedef struct PickerPlatform {
    /* Return 0 on success; a non-zero return makes us fall back to launching
     * the unmodified backend so upstream can report adb errors itself. */
    int (*list_devices)(PickerDeviceList *devices);

    /* Return 1 and fill selected_index on choice, 0 on cancel, -1 on error. */
    int (*choose_device)(const PickerDeviceList *devices, size_t *selected_index);

    /* device is NULL for pass-through; otherwise the selected device and its
     * kind (Android or Ubuntu). Platforms may take a different transport for
     * Ubuntu targets. The selected serial must be passed as -s for Android.
     * Return the exit code of the backend process. */
    int (*launch)(const PickerDevice *device, int argc, char **argv);
} PickerPlatform;

int picker_run(int argc, char **argv, const PickerPlatform *platform);

#endif
