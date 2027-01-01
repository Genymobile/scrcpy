#include "core.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void picker_device_list_init(PickerDeviceList *list) {
    list->items = NULL;
    list->count = 0;
    list->capacity = 0;
}

void picker_device_list_free(PickerDeviceList *list) {
    free(list->items);
    list->items = NULL;
    list->count = 0;
    list->capacity = 0;
}

static int is_option(const char *arg, const char *name) {
    return strcmp(arg, name) == 0;
}

int picker_args_need_picker(int argc, char **argv) {
    for (int i = 1; i < argc; ++i) {
        const char *arg = argv[i];
        if (is_option(arg, "--help") || is_option(arg, "-h") ||
            is_option(arg, "--version") || is_option(arg, "-v") ||
            is_option(arg, "--otg")) {
            return 0;
        }
        if (is_option(arg, "-s") || is_option(arg, "--serial") ||
            strncmp(arg, "--serial=", 9) == 0 ||
            (strncmp(arg, "--tcpip=", 8) == 0 && arg[8] != '\0') ||
            is_option(arg, "-d") || is_option(arg, "--select-usb") ||
            is_option(arg, "-e") || is_option(arg, "--select-tcpip")) {
            return 0;
        }
        /* getopt also accepts the serial attached to the short option. */
        if (arg[0] == '-' && arg[1] == 's' && arg[2] != '\0') {
            return 0;
        }
    }
    return 1;
}

static char *next_token(char **cursor) {
    char *p = *cursor;
    while (*p == ' ' || *p == '\t') {
        ++p;
    }
    if (*p == '\0') {
        *cursor = p;
        return NULL;
    }
    char *start = p;
    while (*p != '\0' && *p != ' ' && *p != '\t') {
        ++p;
    }
    if (*p != '\0') {
        *p++ = '\0';
    }
    *cursor = p;
    return start;
}

static int line_has_text(const char *line, size_t len, const char *needle) {
    const size_t nlen = strlen(needle);
    if (nlen > len) {
        return 0;
    }
    for (size_t i = 0; i + nlen <= len; ++i) {
        if (memcmp(line + i, needle, nlen) == 0) {
            return 1;
        }
    }
    return 0;
}

static int serial_is_safe(const char *serial) {
    const size_t len = strlen(serial);
    if (len == 0 || len >= sizeof(((PickerDevice *)0)->serial)) {
        return 0;
    }
    for (size_t i = 0; i < len; ++i) {
        const unsigned char c = (unsigned char)serial[i];
        if (c <= 0x20 || c >= 0x7f) {
            return 0;
        }
    }
    return 1;
}

static int append_online(PickerDeviceList *list, const char *serial,
                         const char *model) {
    if (list->count == list->capacity) {
        size_t capacity = list->capacity == 0 ? 4 : list->capacity * 2;
        PickerDevice *items = realloc(list->items, capacity * sizeof(*items));
        if (items == NULL) {
            return -1;
        }
        list->items = items;
        list->capacity = capacity;
    }
    PickerDevice *device = &list->items[list->count++];
    memset(device, 0, sizeof(*device));
    snprintf(device->serial, sizeof(device->serial), "%s", serial);
    snprintf(device->model, sizeof(device->model), "%s",
             model != NULL && model[0] != '\0' ? model : "Android device");
    device->tcp = strchr(serial, ':') != NULL;
    device->kind = PICKER_KIND_ANDROID;
    return 0;
}

int picker_parse_adb_devices(const char *output, PickerDeviceList *list) {
    if (output == NULL) {
        return 0;
    }
    const char *p = output;
    int after_header = 0;
    while (*p != '\0') {
        const char *end = strchr(p, '\n');
        if (end == NULL) {
            end = p + strlen(p);
        }
        size_t len = (size_t)(end - p);
        if (len > 0 && p[len - 1] == '\r') {
            --len;
        }
        if (!after_header) {
            if (line_has_text(p, len, "List of devices attached")) {
                after_header = 1;
            }
        } else if (len > 0) {
            if (len >= 2048) {
                p = *end == '\0' ? end : end + 1;
                continue;
            }
            char line[2048];
            memcpy(line, p, len);
            line[len] = '\0';
            char *cursor = line;
            char *serial = next_token(&cursor);
            char *state = next_token(&cursor);
            if (serial != NULL && state != NULL && strcmp(state, "device") == 0 &&
                serial_is_safe(serial)) {
                char model[128] = "";
                char *token;
                while ((token = next_token(&cursor)) != NULL) {
                    if (strncmp(token, "model:", 6) == 0) {
                        size_t out = 0;
                        for (const unsigned char *src = (unsigned char *)token + 6;
                             *src != '\0' && out + 1 < sizeof(model); ++src) {
                            if (*src >= 0x20 && *src != 0x7f && *src != '"') {
                                model[out++] = *src == '_' ? ' ' : (char)*src;
                            }
                        }
                        model[out] = '\0';
                    }
                }
                if (append_online(list, serial, model) != 0) {
                    return -1;
                }
            }
        }
        p = *end == '\0' ? end : end + 1;
    }
    return 0;
}

int picker_mark_ubuntu_from_os_release(PickerDevice *device, const char *release) {
    if (device == NULL || release == NULL) {
        return 0;
    }
    /* ADB-connected ARM Linux desktops use the same hardware-video mirror. */
    if (strstr(release, "ID=ubuntu") == NULL &&
        strstr(release, "NAME=\"Ubuntu\"") == NULL &&
        strstr(release, "NAME=Ubuntu") == NULL &&
        strstr(release, "ID=debian") == NULL &&
        strstr(release, "ID=raspbian") == NULL &&
        strstr(release, "ID=armbian") == NULL &&
        strstr(release, "NAME=\"Raspbian") == NULL &&
        strstr(release, "NAME=Raspbian") == NULL &&
        strstr(release, "NAME=\"Raspberry Pi OS") == NULL &&
        strstr(release, "NAME=Raspberry Pi OS") == NULL &&
        strstr(release, "NAME=\"Debian") == NULL &&
        strstr(release, "NAME=Debian") == NULL) {
        return 0;
    }
    device->kind = PICKER_KIND_UBUNTU;
    const char *pretty = strstr(release, "PRETTY_NAME=");
    size_t out = 0;
    if (pretty != NULL) {
        const char *p = pretty + 12;
        if (*p == '"') {
            ++p;
        }
        while (*p != '\0' && *p != '\n' && *p != '\r' && *p != '"' &&
               out + 1 < sizeof(device->model)) {
            device->model[out++] = *p++;
        }
    }
    if (out == 0) {
        snprintf(device->model, sizeof(device->model), "%s", "Ubuntu Linux");
    } else {
        device->model[out] = '\0';
    }
    return 1;
}
