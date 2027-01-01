#include "picker.h"

#include <stdlib.h>

int picker_run(int argc, char **argv, const PickerPlatform *platform) {
    const char *env_serial = getenv("ANDROID_SERIAL");
    if (!picker_args_need_picker(argc, argv) ||
        (env_serial != NULL && env_serial[0] != '\0')) {
        return platform->launch(NULL, argc, argv);
    }

    PickerDeviceList devices;
    picker_device_list_init(&devices);
    if (platform->list_devices(&devices) != 0) {
        picker_device_list_free(&devices);
        return platform->launch(NULL, argc, argv);
    }

    if (devices.count == 0) {
        /* No online device: let scrcpy print its own diagnostics. */
        picker_device_list_free(&devices);
        return platform->launch(NULL, argc, argv);
    }

    int status;
    if (devices.count == 1) {
        status = platform->launch(&devices.items[0], argc, argv);
    } else {
        size_t selected = 0;
        const int choice = platform->choose_device(&devices, &selected);
        if (choice == 0) {
            status = 0;
        } else if (choice < 0 || selected >= devices.count) {
            status = 1;
        } else {
            status = platform->launch(&devices.items[selected], argc, argv);
        }
    }
    picker_device_list_free(&devices);
    return status;
}
