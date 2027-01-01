#ifndef SCRCPY_PICKER_CORE_H
#define SCRCPY_PICKER_CORE_H

#include <stddef.h>

typedef enum PickerDeviceKind {
    PICKER_KIND_ANDROID = 0,
    PICKER_KIND_UBUNTU = 1
} PickerDeviceKind;

typedef struct PickerDevice {
    char serial[256];
    char model[128];
    int tcp;
    PickerDeviceKind kind;
} PickerDevice;

typedef struct PickerDeviceList {
    PickerDevice *items;
    size_t count;
    size_t capacity;
} PickerDeviceList;

void picker_device_list_init(PickerDeviceList *list);
void picker_device_list_free(PickerDeviceList *list);

/* Returns non-zero only when scrcpy may need the picker (no explicit target,
 * no help/version request, not OTG mode). */
int picker_args_need_picker(int argc, char **argv);

/* Append usable (state == "device") entries from `adb devices -l` output.
 * Returns 0 on success (including empty output), -1 on allocation failure. */
int picker_parse_adb_devices(const char *output, PickerDeviceList *list);

/* Detect an Ubuntu target from the contents of /etc/os-release. Android
 * devices have no such file; only positive Ubuntu evidence changes the kind. */
int picker_mark_ubuntu_from_os_release(PickerDevice *device, const char *release);

#endif
