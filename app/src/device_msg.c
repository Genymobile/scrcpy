#include "device_msg.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "util/binary.h"
#include "util/log.h"

ssize_t
sc_device_msg_deserialize(const uint8_t *buf, size_t len,
                          struct sc_device_msg *msg) {
    if (!len) {
        return 0; // no message
    }

    msg->type = buf[0];
    switch (msg->type) {
        case DEVICE_MSG_TYPE_CLIPBOARD: {
            if (len < 5) {
                // at least type + empty string length
                return 0; // no complete message
            }
            size_t clipboard_len = sc_read32be(&buf[1]);
            if (clipboard_len > len - 5) {
                return 0; // no complete message
            }
            char *text = malloc(clipboard_len + 1);
            if (!text) {
                LOG_OOM();
                return -1;
            }
            if (clipboard_len) {
                memcpy(text, &buf[5], clipboard_len);
            }
            text[clipboard_len] = '\0';

            msg->clipboard.text = text;
            return 5 + clipboard_len;
        }
        case DEVICE_MSG_TYPE_ACK_CLIPBOARD: {
            if (len < 9) {
                return 0; // no complete message
            }
            uint64_t sequence = sc_read64be(&buf[1]);
            msg->ack_clipboard.sequence = sequence;
            return 9;
        }
        case DEVICE_MSG_TYPE_UHID_OUTPUT: {
            if (len < 5) {
                // at least id + size
                return 0; // not available
            }
            uint16_t id = sc_read16be(&buf[1]);
            size_t size = sc_read16be(&buf[3]);
            if (size > len - 5) {
                return 0; // not available
            }
            uint8_t *data = malloc(size);
            if (!data) {
                LOG_OOM();
                return -1;
            }
            if (size) {
                memcpy(data, &buf[5], size);
            }

            msg->uhid_output.id = id;
            msg->uhid_output.size = size;
            msg->uhid_output.data = data;

            return 5 + size;
        }
        case DEVICE_MSG_TYPE_UHID_SET_REPORT: {
            if (len < 11) {
                // at least id + request_id + report_id + report_type + size
                return 0; // not available
            }
            uint16_t id = sc_read16be(&buf[1]);
            uint32_t request_id = sc_read32be(&buf[3]);
            uint8_t report_id = buf[7];
            uint8_t report_type = buf[8];
            size_t size = sc_read16be(&buf[9]);
            if (size > len - 11) {
                return 0; // not available
            }
            uint8_t *data = NULL;
            if (size) {
                data = malloc(size);
                if (!data) {
                    LOG_OOM();
                    return -1;
                }
                memcpy(data, &buf[11], size);
            }

            msg->uhid_set_report.id = id;
            msg->uhid_set_report.request_id = request_id;
            msg->uhid_set_report.report_id = report_id;
            msg->uhid_set_report.report_type = report_type;
            msg->uhid_set_report.size = size;
            msg->uhid_set_report.data = data;

            return 11 + size;
        }
        default:
            LOGW("Unknown device message type: %d", (int) msg->type);
            return -1; // error, we cannot recover
    }
}

void
sc_device_msg_destroy(struct sc_device_msg *msg) {
    switch (msg->type) {
        case DEVICE_MSG_TYPE_CLIPBOARD:
            free(msg->clipboard.text);
            break;
        case DEVICE_MSG_TYPE_UHID_OUTPUT:
            free(msg->uhid_output.data);
            break;
        case DEVICE_MSG_TYPE_UHID_SET_REPORT:
            free(msg->uhid_set_report.data);
            break;
        default:
            // nothing to do
            break;
    }
}
