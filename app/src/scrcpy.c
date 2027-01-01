#include "scrcpy.h"

#include <assert.h>
#include <inttypes.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL3/SDL.h>

#include "adb/adb.h"
#include "audio_player.h"
#include "controller.h"
#include "decoder.h"
#include "demuxer.h"
#include "events.h"
#include "file_pusher.h"
#include "hwdec.h"
#include "keyboard_sdk.h"
#include "microphone.h"
#include "mouse_sdk.h"
#include "recorder.h"
#include "screen.h"
#include "sdl_hints.h"
#include "server.h"
#include "uhid/gamepad_uhid.h"
#include "uhid/keyboard_uhid.h"
#include "uhid/mouse_uhid.h"
#ifdef HAVE_USB
# include "usb/aoa_hid.h"
# include "usb/gamepad_aoa.h"
# include "usb/keyboard_aoa.h"
# include "usb/mouse_aoa.h"
# include "usb/usb.h"
#endif
#include "util/acksync.h"
#include "util/log.h"
#include "util/rand.h"
#include "util/str.h"
#include "util/term.h"
#include "util/timeout.h"
#include "util/tick.h"
#ifdef HAVE_V4L2
# include "v4l2_sink.h"
#endif
#include "video_regulator.h"

#define SC_BACKPRESSURE_THRESHOLD 8 // in-flight frames in video regulator

struct scrcpy {
    struct sc_server server;
    struct sc_screen screen;
    struct sc_audio_player audio_player;
    struct sc_demuxer video_demuxer;
    struct sc_demuxer audio_demuxer;
    struct sc_decoder video_decoder;
    struct sc_decoder audio_decoder;
    struct sc_hwdec hwdec;
    struct sc_recorder recorder;
    struct sc_video_regulator video_regulator;
#ifdef HAVE_V4L2
    struct sc_v4l2_sink v4l2_sink;
    struct sc_video_regulator v4l2_regulator;
#endif
    struct sc_controller controller;
    struct sc_file_pusher file_pusher;
#ifdef HAVE_USB
    struct sc_usb usb;
    struct sc_aoa aoa;
    // sequence/ack helper to synchronize clipboard and Ctrl+v via HID
    struct sc_acksync acksync;
#endif
    struct sc_uhid_devices uhid_devices;
    struct sc_microphone microphone;
    union {
        struct sc_keyboard_sdk keyboard_sdk;
        struct sc_keyboard_uhid keyboard_uhid;
#ifdef HAVE_USB
        struct sc_keyboard_aoa keyboard_aoa;
#endif
    };
    union {
        struct sc_mouse_sdk mouse_sdk;
        struct sc_mouse_uhid mouse_uhid;
#ifdef HAVE_USB
        struct sc_mouse_aoa mouse_aoa;
#endif
    };
    union {
        struct sc_gamepad_uhid gamepad_uhid;
#ifdef HAVE_USB
        struct sc_gamepad_aoa gamepad_aoa;
#endif
    };
    struct sc_timeout timeout;
};

static enum scrcpy_exit_code
event_loop(struct scrcpy *s, bool has_screen) {
    SDL_Event event;
    while (SDL_WaitEvent(&event)) {
        switch (event.type) {
            case SC_EVENT_DEVICE_DISCONNECTED:
                LOGW("Device disconnected");
                if (has_screen) {
                    if (!sc_screen_handle_event(&s->screen, &event)) {
                        return SCRCPY_EXIT_FAILURE;
                    }
                }
                return SCRCPY_EXIT_DISCONNECTED;
            case SC_EVENT_DEMUXER_ERROR:
                LOGE("Demuxer error");
                return SCRCPY_EXIT_FAILURE;
            case SC_EVENT_CONTROLLER_ERROR:
                LOGE("Controller error");
                return SCRCPY_EXIT_FAILURE;
            case SC_EVENT_MICROPHONE_ERROR:
                LOGE("Microphone error");
                return SCRCPY_EXIT_FAILURE;
            case SC_EVENT_DECODER_ERROR:
                LOGE("Decoder error");
                return SCRCPY_EXIT_FAILURE;
            case SC_EVENT_RECORDER_ERROR:
                LOGE("Recorder error");
                return SCRCPY_EXIT_FAILURE;
            case SC_EVENT_AOA_OPEN_ERROR:
                LOGE("AOA open error");
                return SCRCPY_EXIT_FAILURE;
            case SC_EVENT_TIME_LIMIT_REACHED:
                LOGI("Time limit reached");
                return SCRCPY_EXIT_SUCCESS;
            case SDL_EVENT_QUIT:
                LOGD("User requested to quit");
                return SCRCPY_EXIT_SUCCESS;
            default:
                if (has_screen) {
                    if (!sc_screen_handle_event(&s->screen, &event)) {
                        return SCRCPY_EXIT_FAILURE;
                    }
                }
                break;
        }
    }
    return SCRCPY_EXIT_FAILURE;
}

// Return true on success, false on error
static bool
await_for_server(bool *connected) {
    SDL_Event event;
    while (SDL_WaitEvent(&event)) {
        switch (event.type) {
            case SDL_EVENT_QUIT:
                if (connected) {
                    *connected = false;
                }
                return true;
            case SC_EVENT_SERVER_CONNECTION_FAILED:
                return false;
            case SC_EVENT_SERVER_CONNECTED:
                if (connected) {
                    *connected = true;
                }
                return true;
            default:
                break;
        }
    }

    LOGE("SDL_WaitEvent() error: %s", SDL_GetError());
    return false;
}

static void
sc_decoder_on_ended(struct sc_decoder *decoder, bool success, void *userdata) {
    (void) decoder;
    (void) userdata;

    if (!success) {
        sc_push_event(SC_EVENT_DECODER_ERROR);
    }
}

static void
sc_recorder_on_ended(struct sc_recorder *recorder, bool success,
                     void *userdata) {
    (void) recorder;
    (void) userdata;

    if (!success) {
        sc_push_event(SC_EVENT_RECORDER_ERROR);
    }
}

static void
sc_video_demuxer_on_ended(struct sc_demuxer *demuxer,
                          enum sc_demuxer_status status, void *userdata) {
    (void) demuxer;
    (void) userdata;

    // The device may not decide to disable the video
    assert(status != SC_DEMUXER_STATUS_DISABLED);

    if (status == SC_DEMUXER_STATUS_EOS) {
        sc_push_event(SC_EVENT_DEVICE_DISCONNECTED);
    } else {
        sc_push_event(SC_EVENT_DEMUXER_ERROR);
    }
}

static void
sc_audio_demuxer_on_ended(struct sc_demuxer *demuxer,
                          enum sc_demuxer_status status, void *userdata) {
    (void) demuxer;

    const struct scrcpy_options *options = userdata;

    // Contrary to the video demuxer, keep mirroring if only the audio fails
    // (unless --require-audio is set).
    if (status == SC_DEMUXER_STATUS_EOS) {
        sc_push_event(SC_EVENT_DEVICE_DISCONNECTED);
    } else if (status == SC_DEMUXER_STATUS_ERROR
            || (status == SC_DEMUXER_STATUS_DISABLED
                && options->require_audio)) {
        sc_push_event(SC_EVENT_DEMUXER_ERROR);
    }
}

static void
sc_controller_on_ended(struct sc_controller *controller, bool error,
                       void *userdata) {
    // Note: this function may be called twice, once from the controller thread
    // and once from the receiver thread
    (void) controller;
    (void) userdata;

    if (error) {
        sc_push_event(SC_EVENT_CONTROLLER_ERROR);
    } else {
        sc_push_event(SC_EVENT_DEVICE_DISCONNECTED);
    }
}

static void
sc_microphone_on_ended(struct sc_microphone *mic, bool error, void *userdata) {
    (void) mic;
    (void) userdata;

    if (error) {
        sc_push_event(SC_EVENT_MICROPHONE_ERROR);
    } else {
        sc_push_event(SC_EVENT_DEVICE_DISCONNECTED);
    }
}

static void
sc_server_on_connection_failed(struct sc_server *server, void *userdata) {
    (void) server;
    (void) userdata;

    sc_push_event(SC_EVENT_SERVER_CONNECTION_FAILED);
}

static void
sc_server_on_connected(struct sc_server *server, void *userdata) {
    (void) server;
    (void) userdata;

    sc_push_event(SC_EVENT_SERVER_CONNECTED);
}

static void
sc_server_on_disconnected(struct sc_server *server, void *userdata) {
    (void) server;
    (void) userdata;

    LOGD("Server disconnected");
    // Do nothing, the disconnection will be handled by the "stream stopped"
    // event
}

static void
sc_timeout_on_timeout(struct sc_timeout *timeout, void *userdata) {
    (void) timeout;
    (void) userdata;

    sc_push_event(SC_EVENT_TIME_LIMIT_REACHED);
}

// Generate a scrcpy id to differentiate multiple running scrcpy instances
static uint32_t
scrcpy_generate_scid(void) {
    struct sc_rand rand;
    sc_rand_init(&rand);
    // Only use 31 bits to avoid issues with signed values on the Java-side
    return sc_rand_u32(&rand) & 0x7FFFFFFF;
}

static void
set_terminal_title_with_prefix(const char *value) {
    char title[128];
    memcpy(title, "scrcpy - ", 9);
    size_t trunc_len = sc_str_utf8_truncation_index(value, 128 - 9 - 1);
    assert(trunc_len <= 128 - 9 - 1);
    memcpy(&title[9], value, trunc_len);
    title[9 + trunc_len] = '\0';
    sc_term_set_title(title);
}

static bool
sc_init_video_hwdec(struct sc_hwdec *hwdec, enum sc_hwdec_mode mode,
                    struct sc_screen *screen) {
    enum AVHWDeviceType hw_type = AV_HWDEVICE_TYPE_NONE;
    const char *hw_device = NULL;
    SDL_Renderer *renderer = NULL;
    if (screen) {
        hw_type = sc_screen_get_hw_type(screen);
        hw_device = sc_screen_get_hw_device(screen);
        renderer = screen->renderer;
    }
    bool hw_forced = hw_type != AV_HWDEVICE_TYPE_NONE
                  && mode != SC_HWDEC_MODE_AUTO;
    if (sc_hwdec_init(hwdec, hw_type, hw_device, hw_forced, renderer)) {
        return true;
    }

    // The software decoder cannot fail
    assert(hw_type != AV_HWDEVICE_TYPE_NONE);

    if (mode != SC_HWDEC_MODE_AUTO) {
        LOGE("Hardware decoder %s unavailable",
             av_hwdevice_get_type_name(hw_type));
        return false;
    }

    // The screen created its interop according to the requested hardware
    // decoder mode, but in the end the hardware decoder is unavailable, fall
    // back to software decoding and replace the screen interop with a software
    // interop.
    LOGI("Hardware decoding unavailable; using software decoding");
    if (!sc_screen_disable_hwdec(screen)) {
        return false;
    }

    // Initialize software decoder
    return sc_hwdec_init(hwdec, AV_HWDEVICE_TYPE_NONE, NULL, false, NULL);
}

enum scrcpy_exit_code
scrcpy(struct scrcpy_options *options) {
#ifndef NDEBUG
    // In DEBUG mode, allocate the struct on the heap so that LSAN detects leaks
    struct scrcpy *s = malloc(sizeof(*s));
    if (!s) {
        LOG_OOM();
        return SCRCPY_EXIT_FAILURE;
    }
    // Detect missing initializations
    memset(s, 42, sizeof(*s));
# else
    static struct scrcpy scrcpy;
    struct scrcpy *s = &scrcpy;
#endif

    enum scrcpy_exit_code ret = SCRCPY_EXIT_FAILURE;

    // Minimal SDL initialization
    if (!SDL_Init(SDL_INIT_EVENTS)) {
        LOGE("Could not initialize SDL: %s", SDL_GetError());
        goto release;
    }

    atexit(SDL_Quit);

    bool server_started = false;
    bool file_pusher_initialized = false;
    bool recorder_initialized = false;
    bool recorder_started = false;
#ifdef HAVE_V4L2
    bool v4l2_sink_initialized = false;
    bool v4l2_regulator_initialized = false;
#endif
    bool video_regulator_initialized = false;
    bool video_demuxer_started = false;
    bool audio_demuxer_started = false;
    bool hwdec_initialized = false;
    bool video_decoder_initialized = false;
    bool video_decoder_started = false;
    bool audio_decoder_initialized = false;
    bool audio_decoder_started = false;
#ifdef HAVE_USB
    bool aoa_hid_initialized = false;
    bool keyboard_aoa_initialized = false;
    bool mouse_aoa_initialized = false;
    bool gamepad_aoa_initialized = false;
#endif
    bool controller_initialized = false;
    bool controller_started = false;
    bool microphone_initialized = false;
    bool microphone_started = false;
    bool screen_initialized = false;
    bool timeout_initialized = false;
    bool timeout_started = false;
    bool disconnected = false;

    struct sc_acksync *acksync = NULL;

    uint32_t scid = scrcpy_generate_scid();

    struct sc_server_params params = {
        .scid = scid,
        .req_serial = options->serial,
        .select_usb = options->select_usb,
        .select_tcpip = options->select_tcpip,
        .log_level = options->log_level,
        .video_codec = options->video_codec,
        .audio_codec = options->audio_codec,
        .video_source = options->video_source,
        .audio_source = options->audio_source,
        .camera_facing = options->camera_facing,
        .crop = options->crop,
        .port_range = options->port_range,
        .tunnel_host = options->tunnel_host,
        .tunnel_port = options->tunnel_port,
        .min_size_alignment = options->min_size_alignment,
        .max_size = options->max_size,
        .video_bit_rate = options->video_bit_rate,
        .audio_bit_rate = options->audio_bit_rate,
        .max_fps = options->max_fps,
        .angle = options->angle,
        .screen_off_timeout = options->screen_off_timeout,
        .capture_orientation = options->capture_orientation,
        .capture_orientation_lock = options->capture_orientation_lock,
        .control = options->control,
        .display_id = options->display_id,
        .new_display = options->new_display,
        .vd_name = options->vd_name,
        .display_ime_policy = options->display_ime_policy,
        .video = options->video,
        .audio = options->audio,
        .audio_dup = options->audio_dup,
        .microphone = options->forward_microphone,
        .show_touches = options->show_touches,
        .stay_awake = options->stay_awake,
        .video_codec_options = options->video_codec_options,
        .audio_codec_options = options->audio_codec_options,
        .video_encoder = options->video_encoder,
        .audio_encoder = options->audio_encoder,
        .camera_id = options->camera_id,
        .camera_size = options->camera_size,
        .camera_ar = options->camera_ar,
        .camera_fps = options->camera_fps,
        .force_adb_forward = options->force_adb_forward,
        .power_off_on_close = options->power_off_on_close,
        .clipboard_autosync = options->clipboard_autosync,
        .downsize_on_error = options->downsize_on_error,
        .tcpip = options->tcpip,
        .tcpip_dst = options->tcpip_dst,
        .cleanup = options->cleanup,
        .power_on = options->power_on,
        .camera_high_speed = options->camera_high_speed,
        .camera_torch = options->camera_torch,
        .camera_zoom = options->camera_zoom,
        .vd_destroy_content = options->vd_destroy_content,
        .vd_system_decorations = options->vd_system_decorations,
        .vd_desktop_mode = options->vd_desktop_mode,
        .keep_active = options->keep_active,
        .flex_display = options->flex_display,
        .ignore_video_encoder_constraints =
            options->ignore_video_encoder_constraints,
        .list = options->list,
    };

    static const struct sc_server_callbacks cbs = {
        .on_connection_failed = sc_server_on_connection_failed,
        .on_connected = sc_server_on_connected,
        .on_disconnected = sc_server_on_disconnected,
    };
    if (!sc_server_init(&s->server, &params, &cbs, NULL)) {
        goto release;
    }

#ifdef _WIN32
    sc_set_windows_ctrl_c_handler();
#endif

    // Set hints before starting the server thread to avoid race conditions in
    // SDL
    sc_sdl_set_hints(options->render_driver, options->disable_screensaver);

    if (!sc_server_start(&s->server)) {
        goto end;
    }

    server_started = true;

    if (options->list) {
        bool ok = await_for_server(NULL);
        ret = ok ? SCRCPY_EXIT_SUCCESS : SCRCPY_EXIT_FAILURE;
        goto end;
    }

    // playback implies capture
    assert(!options->video_playback || options->video);
    assert(!options->audio_playback || options->audio);

    if (options->window ||
            (options->control && options->clipboard_autosync)) {
        // Initialize the video subsystem even if --no-video or
        // --no-video-playback is passed so that clipboard synchronization
        // still works.
        // <https://github.com/Genymobile/scrcpy/issues/4418>
        if (!SDL_Init(SDL_INIT_VIDEO)) {
            // If it fails, it is an error only if video playback is enabled
            if (options->video_playback) {
                LOGE("Could not initialize SDL video: %s", SDL_GetError());
                goto end;
            } else {
                LOGW("Could not initialize SDL video: %s", SDL_GetError());
            }
        }
    }

    if (options->audio_playback || options->forward_microphone) {
        if (!SDL_Init(SDL_INIT_AUDIO)) {
            LOGE("Could not initialize SDL audio: %s", SDL_GetError());
            goto end;
        }
    }

    if (options->gamepad_input_mode != SC_GAMEPAD_INPUT_MODE_DISABLED) {
        // Detect the joysticks while the server is starting, but do not
        // initialize the gamepad subsystem yet, so that the
        // SDL_EVENT_GAMEPAD_ADDED events are not discarded by
        // await_for_server()
        if (!SDL_Init(SDL_INIT_JOYSTICK)) {
            LOGE("Could not initialize SDL joystick: %s", SDL_GetError());
            goto end;
        }
    }

    // Await for server without blocking Ctrl+C handling
    bool connected;
    if (!await_for_server(&connected)) {
        LOGE("Server connection failed");
        goto end;
    }

    if (!connected) {
        // This is not an error, user requested to quit
        LOGD("User requested to quit");
        ret = SCRCPY_EXIT_SUCCESS;
        goto end;
    }

    LOGD("Server connected");

    if (options->gamepad_input_mode != SC_GAMEPAD_INPUT_MODE_DISABLED) {
        // On initialization, SDL posts an SDL_EVENT_GAMEPAD_ADDED event for
        // each gamepad already connected. Initialize the gamepad subsystem only
        // after await_for_server(), which would otherwise discard these events
        if (!SDL_Init(SDL_INIT_GAMEPAD)) {
            LOGE("Could not initialize SDL gamepad: %s", SDL_GetError());
            goto end;
        }
    }

    // It is necessarily initialized here, since the device is connected
    struct sc_server_info *info = &s->server.info;

    const char *window_title =
        options->window_title ? options->window_title : info->device_name;
    assert(window_title);

    if (options->update_terminal_title) {
        set_terminal_title_with_prefix(window_title);
    }

    const char *serial = s->server.serial;
    assert(serial);

    struct sc_file_pusher *fp = NULL;

    if (options->window && options->control) {
        if (!sc_file_pusher_init(&s->file_pusher, &s->controller, serial,
                                 options->push_target)) {
            goto end;
        }
        fp = &s->file_pusher;
        file_pusher_initialized = true;
    }

    bool has_video_buffer = options->video_buffer;
#ifdef HAVE_V4L2
    has_video_buffer |= options->v4l2_buffer;
#endif

    if (options->video) {
        static const struct sc_demuxer_callbacks video_demuxer_cbs = {
            .on_ended = sc_video_demuxer_on_ended,
        };
        // If a video buffer is present, then the recv date must be set
        bool set_recv_date = has_video_buffer;
        sc_demuxer_init(&s->video_demuxer, "video", s->server.video_socket,
                        set_recv_date, &video_demuxer_cbs, NULL);
    }

    if (options->audio) {
        static const struct sc_demuxer_callbacks audio_demuxer_cbs = {
            .on_ended = sc_audio_demuxer_on_ended,
        };
        sc_demuxer_init(&s->audio_demuxer, "audio", s->server.audio_socket,
                        false, &audio_demuxer_cbs, options);
    }

    static const struct sc_decoder_callbacks decoder_cbs = {
        .on_ended = sc_decoder_on_ended,
    };

    if (options->record_filename) {
        static const struct sc_recorder_callbacks recorder_cbs = {
            .on_ended = sc_recorder_on_ended,
        };
        if (!sc_recorder_init(&s->recorder, options->record_filename,
                              options->record_format, options->video,
                              options->audio, options->record_orientation,
                              &recorder_cbs, NULL)) {
            goto end;
        }
        recorder_initialized = true;

        if (!sc_recorder_start(&s->recorder)) {
            goto end;
        }
        recorder_started = true;

        if (options->video) {
            sc_packet_source_add_sink(&s->video_demuxer.packet_source,
                                      &s->recorder.video_packet_sink);
        }
        if (options->audio) {
            sc_packet_source_add_sink(&s->audio_demuxer.packet_source,
                                      &s->recorder.audio_packet_sink);
        }
    }

    struct sc_controller *controller = NULL;
    struct sc_key_processor *kp = NULL;
    struct sc_mouse_processor *mp = NULL;
    struct sc_gamepad_processor *gp = NULL;

    bool text_input = false;

    if (options->control) {
        static const struct sc_controller_callbacks controller_cbs = {
            .on_ended = sc_controller_on_ended,
        };

        if (!sc_controller_init(&s->controller, s->server.control_socket,
            &controller_cbs, NULL)) {
            goto end;
        }
        controller_initialized = true;

        controller = &s->controller;

#ifdef HAVE_USB
        bool use_keyboard_aoa =
            options->keyboard_input_mode == SC_KEYBOARD_INPUT_MODE_AOA;
        bool use_mouse_aoa =
            options->mouse_input_mode == SC_MOUSE_INPUT_MODE_AOA;
        bool use_gamepad_aoa =
            options->gamepad_input_mode == SC_GAMEPAD_INPUT_MODE_AOA;
        if (use_keyboard_aoa || use_mouse_aoa || use_gamepad_aoa) {
            bool ok = sc_acksync_init(&s->acksync);
            if (!ok) {
                goto end;
            }

            ok = sc_usb_init(&s->usb);
            if (!ok) {
                LOGE("Failed to initialize USB");
                sc_acksync_destroy(&s->acksync);
                goto end;
            }

            assert(serial);
            struct sc_usb_device usb_device;
            ok = sc_usb_select_device(&s->usb, serial, &usb_device);
            if (!ok) {
                sc_usb_destroy(&s->usb);
                sc_acksync_destroy(&s->acksync);
                goto end;
            }

            LOGI("USB device: %s (%04" PRIx16 ":%04" PRIx16 ") %s %s",
                 usb_device.serial, usb_device.vid, usb_device.pid,
                 usb_device.manufacturer, usb_device.product);

            ok = sc_usb_connect(&s->usb, usb_device.device, NULL, NULL);
            sc_usb_device_destroy(&usb_device);
            if (!ok) {
                LOGE("Failed to connect to USB device %s", serial);
                sc_usb_destroy(&s->usb);
                sc_acksync_destroy(&s->acksync);
                goto end;
            }

            ok = sc_aoa_init(&s->aoa, &s->usb, &s->acksync);
            if (!ok) {
                LOGE("Failed to enable HID over AOA");
                sc_usb_disconnect(&s->usb);
                sc_usb_destroy(&s->usb);
                sc_acksync_destroy(&s->acksync);
                goto end;
            }

            bool aoa_fail = false;
            if (use_keyboard_aoa) {
                if (sc_keyboard_aoa_init(&s->keyboard_aoa, &s->aoa)) {
                    keyboard_aoa_initialized = true;
                    kp = &s->keyboard_aoa.key_processor;
                } else {
                    LOGE("Could not initialize HID keyboard");
                    aoa_fail = true;
                    goto aoa_complete;
                }
            }

            if (use_mouse_aoa) {
                if (sc_mouse_aoa_init(&s->mouse_aoa, &s->aoa)) {
                    mouse_aoa_initialized = true;
                    mp = &s->mouse_aoa.mouse_processor;
                } else {
                    LOGE("Could not initialized HID mouse");
                    aoa_fail = true;
                    goto aoa_complete;
                }
            }

            if (use_gamepad_aoa) {
                sc_gamepad_aoa_init(&s->gamepad_aoa, &s->aoa);
                gp = &s->gamepad_aoa.gamepad_processor;
                gamepad_aoa_initialized = true;
            }

aoa_complete:
            if (aoa_fail || !sc_aoa_start(&s->aoa)) {
                sc_acksync_destroy(&s->acksync);
                sc_usb_disconnect(&s->usb);
                sc_usb_destroy(&s->usb);
                sc_aoa_destroy(&s->aoa);
                goto end;
            }

            acksync = &s->acksync;

            aoa_hid_initialized = true;
        }
#else
        assert(options->keyboard_input_mode != SC_KEYBOARD_INPUT_MODE_AOA);
        assert(options->mouse_input_mode != SC_MOUSE_INPUT_MODE_AOA);
#endif

        struct sc_keyboard_uhid *uhid_keyboard = NULL;

        if (options->keyboard_input_mode == SC_KEYBOARD_INPUT_MODE_SDK) {
            sc_keyboard_sdk_init(&s->keyboard_sdk, &s->controller,
                                 options->key_inject_mode,
                                 options->forward_key_repeat);
            kp = &s->keyboard_sdk.key_processor;
            text_input = options->key_inject_mode != SC_KEY_INJECT_MODE_RAW;
        } else if (options->keyboard_input_mode
                == SC_KEYBOARD_INPUT_MODE_UHID) {
            bool ok = sc_keyboard_uhid_init(&s->keyboard_uhid, &s->controller);
            if (!ok) {
                goto end;
            }
            kp = &s->keyboard_uhid.key_processor;
            uhid_keyboard = &s->keyboard_uhid;
        }

        if (options->mouse_input_mode == SC_MOUSE_INPUT_MODE_SDK) {
            sc_mouse_sdk_init(&s->mouse_sdk, &s->controller,
                              options->mouse_hover);
            mp = &s->mouse_sdk.mouse_processor;
        } else if (options->mouse_input_mode == SC_MOUSE_INPUT_MODE_UHID) {
            bool ok = sc_mouse_uhid_init(&s->mouse_uhid, &s->controller);
            if (!ok) {
                goto end;
            }
            mp = &s->mouse_uhid.mouse_processor;
        }

        if (options->gamepad_input_mode == SC_GAMEPAD_INPUT_MODE_UHID) {
            sc_gamepad_uhid_init(&s->gamepad_uhid, &s->controller);
            gp = &s->gamepad_uhid.gamepad_processor;
        }

        struct sc_uhid_devices *uhid_devices = NULL;
        if (uhid_keyboard) {
            sc_uhid_devices_init(&s->uhid_devices, uhid_keyboard);
            uhid_devices = &s->uhid_devices;
        }

        sc_controller_configure(&s->controller, acksync, uhid_devices);

        if (!sc_controller_start(&s->controller)) {
            goto end;
        }
        controller_started = true;
    }

    // There is a controller if and only if control is enabled
    assert(options->control == !!controller);

    if (options->window) {
        struct sc_screen_params screen_params = {
            .video = options->video_playback,
            .camera = options->video_source == SC_VIDEO_SOURCE_CAMERA,
            .flex_display = options->flex_display,
            .controller = controller,
            .fp = fp,
            .kp = kp,
            .mp = mp,
            .gp = gp,
            .mouse_bindings = options->mouse_bindings,
            .text_input = text_input,
            .legacy_paste = options->legacy_paste,
            .clipboard_autosync = options->clipboard_autosync,
            .shortcut_mods = options->shortcut_mods,
            .window_title = window_title,
            .always_on_top = options->always_on_top,
            .window_x = options->window_x,
            .window_y = options->window_y,
            .window_width = options->window_width,
            .window_height = options->window_height,
            .background_color = options->background_color,
            .window_aspect_ratio_lock = options->window_aspect_ratio_lock,
            .window_borderless = options->window_borderless,
            .render_fit = options->render_fit,
            .orientation = options->display_orientation,
            .mipmaps = options->mipmaps,
            .hwdec_mode = options->hwdec_mode,
            .fullscreen = options->fullscreen,
            .start_fps_counter = options->start_fps_counter,
        };

        if (!sc_screen_init(&s->screen, &screen_params)) {
            goto end;
        }
        screen_initialized = true;
    }

    bool needs_video_decoder = options->video_playback;
    bool needs_audio_decoder = options->audio_playback;
#ifdef HAVE_V4L2
    needs_video_decoder |= !!options->v4l2_device;
#endif
    if (needs_video_decoder) {
        struct sc_screen *screen = options->video_playback ? &s->screen : NULL;
        assert(!screen || screen_initialized);

        if (!sc_init_video_hwdec(&s->hwdec, options->hwdec_mode, screen)) {
            goto end;
        }
        hwdec_initialized = true;

        // If a video buffer is present, then the recv date must be forwarded
        // from the AVPacket to the AVFrame
        bool copy_opaque = has_video_buffer;
        if (!sc_decoder_init(&s->video_decoder, "video", &s->hwdec, copy_opaque,
                             &decoder_cbs, NULL)) {
            goto end;
        }
        video_decoder_initialized = true;

        sc_packet_source_add_sink(&s->video_demuxer.packet_source,
                                  &s->video_decoder.packet_sink);

        if (!sc_decoder_start(&s->video_decoder)) {
            goto end;
        }
        video_decoder_started = true;
    }

    if (needs_audio_decoder) {
        if (!sc_decoder_init(&s->audio_decoder, "audio", NULL, false,
                             &decoder_cbs, NULL)) {
            goto end;
        }
        audio_decoder_initialized = true;

        sc_packet_source_add_sink(&s->audio_demuxer.packet_source,
                                  &s->audio_decoder.packet_sink);

        if (!sc_decoder_start(&s->audio_decoder)) {
            goto end;
        }
        audio_decoder_started = true;
    }

    if (options->video_playback) {
        assert(options->window);
        assert(screen_initialized);
        struct sc_frame_source *src = &s->video_decoder.frame_source;
        if (options->video_buffer) {
            uint32_t backpressure_threshold = SC_BACKPRESSURE_THRESHOLD;
#ifdef HAVE_V4L2
            if (options->v4l2_device && options->v4l2_buffer
                    && options->v4l2_buffer < options->video_buffer) {
                // Disable the backpressure threshold for this video regulator,
                // it will be handled by the v4l2 video regulator
                backpressure_threshold = 0; // disabled
            }
#endif
            if (!sc_video_regulator_init(&s->video_regulator,
                                         options->video_buffer, true,
                                         backpressure_threshold)) {
                goto end;
            }
            video_regulator_initialized = true;
            sc_frame_source_add_sink(src, &s->video_regulator.frame_sink);
            src = &s->video_regulator.frame_source;
        }

        sc_frame_source_add_sink(src, &s->screen.frame_sink);
    }

    if (options->audio_playback) {
        sc_audio_player_init(&s->audio_player, options->audio_buffer,
                             options->audio_output_buffer);
        sc_frame_source_add_sink(&s->audio_decoder.frame_source,
                                 &s->audio_player.frame_sink);
    }

#ifdef HAVE_V4L2
    if (options->v4l2_device) {
        if (!sc_v4l2_sink_init(&s->v4l2_sink, options->v4l2_device)) {
            goto end;
        }

        struct sc_frame_source *src = &s->video_decoder.frame_source;
        if (options->v4l2_buffer) {
            uint32_t backpressure_threshold = SC_BACKPRESSURE_THRESHOLD;
            if (options->video_playback && options->video_buffer
                    && options->video_buffer <= options->v4l2_buffer) {
                // Disable the backpressure threshold for this video
                // regulator, it will be handled by the display video regulator
                backpressure_threshold = 0; // disabled
            }
            if (!sc_video_regulator_init(&s->v4l2_regulator,
                                         options->v4l2_buffer,
                                         true, backpressure_threshold)) {
                goto end;
            }
            v4l2_regulator_initialized = true;
            sc_frame_source_add_sink(src, &s->v4l2_regulator.frame_sink);
            src = &s->v4l2_regulator.frame_source;
        }

        sc_frame_source_add_sink(src, &s->v4l2_sink.frame_sink);

        v4l2_sink_initialized = true;
    }
#endif

    // Open the microphone before starting the audio demuxer, because it will open
    // the audio output device from another thread
    if (options->forward_microphone) {
        static const struct sc_microphone_callbacks microphone_cbs = {
            .on_ended = sc_microphone_on_ended,
        };

        if (!sc_microphone_init(&s->microphone, s->server.microphone_socket,
                                &microphone_cbs, NULL)) {
            goto end;
        }
        microphone_initialized = true;

        if (!sc_microphone_start(&s->microphone)) {
            goto end;
        }
        microphone_started = true;
    }

    // Now that the header values have been consumed, the socket(s) will
    // receive the stream(s). Start the demuxer(s).

    if (options->video) {
        if (!sc_demuxer_start(&s->video_demuxer)) {
            goto end;
        }
        video_demuxer_started = true;
    }

    if (options->audio) {
        if (!sc_demuxer_start(&s->audio_demuxer)) {
            goto end;
        }
        audio_demuxer_started = true;
    }

    // If the device screen is to be turned off, send the control message after
    // everything is set up
    if (options->control && options->turn_screen_off) {
        struct sc_control_msg msg;
        msg.type = SC_CONTROL_MSG_TYPE_SET_DISPLAY_POWER;
        msg.set_display_power.on = false;

        if (!sc_controller_push_msg(&s->controller, &msg)) {
            LOGW("Could not request 'set display power'");
        }
    }

    if (options->time_limit) {
        bool ok = sc_timeout_init(&s->timeout);
        if (!ok) {
            goto end;
        }

        timeout_initialized = true;

        sc_tick deadline = sc_tick_now() + options->time_limit;
        static const struct sc_timeout_callbacks cbs = {
            .on_timeout = sc_timeout_on_timeout,
        };

        ok = sc_timeout_start(&s->timeout, deadline, &cbs, NULL);
        if (!ok) {
            goto end;
        }

        timeout_started = true;
    }

    if (options->control && options->start_app) {
        assert(controller);

        char *name = strdup(options->start_app);
        if (!name) {
            LOG_OOM();
            goto end;
        }

        struct sc_control_msg msg;
        msg.type = SC_CONTROL_MSG_TYPE_START_APP;
        msg.start_app.name = name;

        if (!sc_controller_push_msg(controller, &msg)) {
            LOGW("Could not request start app '%s'", name);
            free(name);
        }
    }

    ret = event_loop(s, options->window);

    // Reject all new runnables, and execute the pending ones now
    // (they could access memory that will be cleaned up below)
    sc_main_thread_stop();

    disconnected = ret == SCRCPY_EXIT_DISCONNECTED;

end:
    if (timeout_started) {
        sc_timeout_stop(&s->timeout);
    }

    // The demuxer is not stopped explicitly, because it will stop by itself on
    // end-of-stream
#ifdef HAVE_USB
    if (aoa_hid_initialized) {
        sc_aoa_stop(&s->aoa);
        sc_usb_stop(&s->usb);
    }
#endif
    if (controller_started) {
        sc_controller_stop(&s->controller);
    }
    if (microphone_started) {
        sc_microphone_stop(&s->microphone);
    }
    if (file_pusher_initialized) {
        sc_file_pusher_stop(&s->file_pusher);
    }
    if (video_decoder_started) {
        sc_decoder_stop(&s->video_decoder);
    }
    if (audio_decoder_started) {
        sc_decoder_stop(&s->audio_decoder);
    }
    if (video_regulator_initialized) {
        sc_video_regulator_stop(&s->video_regulator);
    }
#ifdef HAVE_V4L2
    if (v4l2_regulator_initialized) {
        sc_video_regulator_stop(&s->v4l2_regulator);
    }
#endif
    if (recorder_initialized) {
        sc_recorder_stop(&s->recorder);
    }
    if (screen_initialized) {
        sc_screen_interrupt(&s->screen);
    }

    if (server_started) {
        // shutdown the sockets and kill the server
        sc_server_stop(&s->server);
    }

    if (screen_initialized) {
        if (disconnected) {
            sc_screen_handle_disconnection(&s->screen);
        }
        LOGD("Quit...");

        // Close the window immediately, because sc_screen_destroy() may only be
        // called once the video decoder thread is joined (it may take time)
        sc_screen_hide_window(&s->screen);
    }

    if (video_decoder_started) {
        sc_decoder_join(&s->video_decoder);
    }

    if (audio_decoder_started) {
        sc_decoder_join(&s->audio_decoder);
    }

    if (timeout_started) {
        sc_timeout_join(&s->timeout);
    }
    if (timeout_initialized) {
        sc_timeout_destroy(&s->timeout);
    }

    // now that the sockets are shutdown, the demuxer and controller are
    // interrupted, we can join them
    if (video_demuxer_started) {
        sc_demuxer_join(&s->video_demuxer);
    }

    if (audio_demuxer_started) {
        sc_demuxer_join(&s->audio_demuxer);
    }

    if (video_regulator_initialized) {
        sc_video_regulator_destroy(&s->video_regulator);
    }

#ifdef HAVE_V4L2
    if (v4l2_regulator_initialized) {
        sc_video_regulator_destroy(&s->v4l2_regulator);
    }
    if (v4l2_sink_initialized) {
        sc_v4l2_sink_destroy(&s->v4l2_sink);
    }
#endif

#ifdef HAVE_USB
    if (aoa_hid_initialized) {
        sc_aoa_join(&s->aoa);
        sc_aoa_destroy(&s->aoa);
        sc_usb_join(&s->usb);
        sc_usb_disconnect(&s->usb);
        sc_usb_destroy(&s->usb);

        if (keyboard_aoa_initialized) {
            sc_keyboard_aoa_destroy(&s->keyboard_aoa);
        }
        if (mouse_aoa_initialized) {
            sc_mouse_aoa_destroy(&s->mouse_aoa);
        }
        if (gamepad_aoa_initialized) {
            sc_gamepad_aoa_destroy(&s->gamepad_aoa);
        }
    }
#endif

    if (video_decoder_initialized) {
        sc_decoder_destroy(&s->video_decoder);
    }

    // The hwdec must outlive the video decoder
    if (hwdec_initialized) {
        sc_hwdec_destroy(&s->hwdec);
    }

    if (audio_decoder_initialized) {
        sc_decoder_destroy(&s->audio_decoder);
    }

    // Destroy the screen only after the video demuxer is guaranteed to be
    // finished, because otherwise the screen could receive new frames after
    // destruction
    if (screen_initialized) {
        sc_screen_join(&s->screen);
        sc_screen_destroy(&s->screen);
    }

    if (file_pusher_initialized) {
        sc_file_pusher_join(&s->file_pusher);
        sc_file_pusher_destroy(&s->file_pusher);
    }

    if (controller_started) {
        sc_controller_join(&s->controller);
    }
    if (controller_initialized) {
        sc_controller_destroy(&s->controller);
    }

    if (microphone_started) {
        sc_microphone_join(&s->microphone);
    }
    if (microphone_initialized) {
        sc_microphone_destroy(&s->microphone);
    }

#ifdef HAVE_USB
    if (acksync) {
        // Must be destroyed after the controller is joined
        sc_acksync_destroy(acksync);
    }
#endif

    if (recorder_started) {
        sc_recorder_join(&s->recorder);
    }
    if (recorder_initialized) {
        sc_recorder_destroy(&s->recorder);
    }

    if (server_started) {
        sc_server_join(&s->server);
    }

    if (options->kill_adb_on_close) {
        LOGI("Killing adb server...");
        // Must be called before sc_server_destroy(), because it calls
        // sc_adb_destroy().
        // uninterruptible (intr == NULL), but in practice it's very quick
        sc_adb_kill_server(NULL, SC_ADB_SILENT);
    }

    sc_server_destroy(&s->server);

release:
#ifndef NDEBUG
    // In DEBUG mode, the struct is dynamically allocated
    free(s);
#endif

    return ret;
}
