#include "common.h"

#include <assert.h>
#include <string.h>

#include "cli.h"
#include "options.h"

static void test_flag_version(void) {
    struct scrcpy_cli_args args = {
        .opts = scrcpy_options_default,
        .help = false,
        .version = false,
    };

    char *argv[] = {"scrcpy", "-v"};

    bool ok = scrcpy_init_from_argv(&args, 2, argv);
    assert(ok);
    assert(!args.help);
    assert(args.version);
}

static void test_flag_help(void) {
    struct scrcpy_cli_args args = {
        .opts = scrcpy_options_default,
        .help = false,
        .version = false,
    };

    char *argv[] = {"scrcpy", "-h"};

    bool ok = scrcpy_init_from_argv(&args, 2, argv);
    assert(ok);
    assert(args.help);
    assert(!args.version);
}

static void test_options(void) {
    struct scrcpy_cli_args args = {
        .opts = scrcpy_options_default,
        .help = false,
        .version = false,
    };

    char *argv[] = {
        "scrcpy",
        "--always-on-top",
        "--video-bit-rate", "5M",
        "--crop", "100:200:300:400",
        "--fullscreen",
        "--max-fps", "30",
        "--max-size", "1024",
        // "--no-control" is not compatible with "--turn-screen-off"
        // "--no-playback" is not compatible with "--fulscreen"
        "--port", "1234:1236",
        "--push-target", "/sdcard/Movies",
        "--record", "file",
        "--record-format", "mkv",
        "--serial", "0123456789abcdef",
        "--show-touches",
        "--turn-screen-off",
        "--prefer-text",
        "--window-title", "my device",
        "--window-x", "100",
        "--window-y", "-1",
        "--window-width", "600",
        "--window-height", "0",
        "--window-borderless",
    };

    bool ok = scrcpy_init_from_argv(&args, ARRAY_LEN(argv), argv);
    assert(ok);

    const struct scrcpy_options *opts = &args.opts;
    assert(opts->always_on_top);
    assert(opts->video_bit_rate == 5000000);
    assert(!strcmp(opts->crop, "100:200:300:400"));
    assert(opts->fullscreen);
    assert(!strcmp(opts->max_fps, "30"));
    assert(opts->max_size == 1024);
    assert(opts->port_range.first == 1234);
    assert(opts->port_range.last == 1236);
    assert(!strcmp(opts->push_target, "/sdcard/Movies"));
    assert(!strcmp(opts->record_filename, "file"));
    assert(opts->record_format == SC_RECORD_FORMAT_MKV);
    assert(!strcmp(opts->serial, "0123456789abcdef"));
    assert(opts->show_touches);
    assert(opts->turn_screen_off);
    assert(opts->key_inject_mode == SC_KEY_INJECT_MODE_TEXT);
    assert(!strcmp(opts->window_title, "my device"));
    assert(opts->window_x == 100);
    assert(opts->window_y == -1);
    assert(opts->window_width == 600);
    assert(opts->window_height == 0);
    assert(opts->window_borderless);
}

static void test_options2(void) {
    struct scrcpy_cli_args args = {
        .opts = scrcpy_options_default,
        .help = false,
        .version = false,
    };

    char *argv[] = {
        "scrcpy",
        "--no-control",
        "--no-playback",
        "--record", "file.mp4", // cannot enable --no-playback without recording
    };

    bool ok = scrcpy_init_from_argv(&args, ARRAY_LEN(argv), argv);
    assert(ok);

    const struct scrcpy_options *opts = &args.opts;
    assert(!opts->control);
    assert(!opts->video_playback);
    assert(!opts->audio_playback);
    assert(!strcmp(opts->record_filename, "file.mp4"));
    assert(opts->record_format == SC_RECORD_FORMAT_MP4);
}

static void test_list_options(void) {
    struct scrcpy_cli_args args = {
        .opts = scrcpy_options_default,
        .help = false,
        .version = false,
    };

    assert(!args.opts.list);

    char *argv[] = {
        "scrcpy",
        "--list-encoders",
        "--list-displays",
        "--list-cameras",
        "--list-camera-sizes",
        "--list-apps",
    };

    bool ok = scrcpy_init_from_argv(&args, ARRAY_LEN(argv), argv);
    assert(ok);

    const struct scrcpy_options *opts = &args.opts;
    assert(opts->list == (SC_OPTION_LIST_ENCODERS
                        | SC_OPTION_LIST_DISPLAYS
                        | SC_OPTION_LIST_CAMERAS
                        | SC_OPTION_LIST_CAMERA_SIZES
                        | SC_OPTION_LIST_APPS));
}

static void test_vd_enable_freeform(void) {
    struct scrcpy_cli_args args = {
        .opts = scrcpy_options_default,
    };
    assert(!args.opts.vd_enable_freeform);
    assert(!args.opts.vd_desktop_mode);

    char *desktop[] = {
        "scrcpy", "--new-display", "--vd-desktop-mode", "--no-cleanup",
    };
    bool ok = scrcpy_init_from_argv(&args, ARRAY_LEN(desktop), desktop);
    assert(ok);
    assert(args.opts.vd_desktop_mode);
    assert(!args.opts.vd_enable_freeform);
    assert(!args.opts.cleanup);

    args.opts = scrcpy_options_default;
    char *argv[] = {"scrcpy", "--new-display", "--vd-enable-freeform"};
    ok = scrcpy_init_from_argv(&args, ARRAY_LEN(argv), argv);
    assert(ok);
    assert(args.opts.new_display);
    assert(args.opts.vd_enable_freeform);
    assert(args.opts.vd_system_decorations);
    assert(args.opts.cleanup);

    args.opts = scrcpy_options_default;
    char *reversed[] = {
        "scrcpy", "--vd-enable-freeform", "--vd-name=Work",
        "--vd-desktop-mode", "--new-display=1920x1080/240",
    };
    ok = scrcpy_init_from_argv(&args, ARRAY_LEN(reversed), reversed);
    assert(ok);
    assert(args.opts.vd_desktop_mode);
    assert(args.opts.vd_enable_freeform);
    assert(!strcmp(args.opts.new_display, "1920x1080/240"));
    assert(args.opts.vd_name && !strcmp(args.opts.vd_name, "Work"));
}

static void test_vd_enable_freeform_invalid_options(void) {
    char *cases[][5] = {
        {"scrcpy", "--vd-enable-freeform", NULL},
        {"scrcpy", "--new-display", "--vd-desktop-mode",
         "--no-vd-system-decorations", NULL},
        {"scrcpy", "--new-display", "--vd-enable-freeform", "--no-cleanup",
         NULL},
        {"scrcpy", "--no-cleanup", "--vd-enable-freeform", "--new-display",
         NULL},
        {"scrcpy", "--new-display", "--vd-enable-freeform",
         "--no-vd-system-decorations", NULL},
        {"scrcpy", "--no-vd-system-decorations", "--vd-enable-freeform",
         "--new-display", NULL},
        {"scrcpy", "--new-display", "--vd-enable-freeform=false", NULL},
        {"scrcpy", "--new-display", "--vd-enable-freeform", "--no-video",
         NULL},
        {"scrcpy", "--new-display", "--vd-enable-freeform",
         "--video-source=camera", NULL},
#ifdef HAVE_USB
        {"scrcpy", "--new-display", "--vd-enable-freeform", "--otg", NULL},
#endif
    };
    for (size_t i = 0; i < ARRAY_LEN(cases); ++i) {
        int argc = 0;
        while (cases[i][argc]) {
            ++argc;
        }
        struct scrcpy_cli_args args = {
            .opts = scrcpy_options_default,
        };
        bool ok = scrcpy_init_from_argv(&args, argc, cases[i]);
        assert(!ok);
    }
}

static void test_parse_shortcut_mods(void) {
    uint8_t mods;
    bool ok;

    ok = sc_parse_shortcut_mods("lctrl", &mods);
    assert(ok);
    assert(mods == SC_SHORTCUT_MOD_LCTRL);

    ok = sc_parse_shortcut_mods("rctrl,lalt", &mods);
    assert(ok);
    assert(mods == (SC_SHORTCUT_MOD_RCTRL | SC_SHORTCUT_MOD_LALT));

    ok = sc_parse_shortcut_mods("lsuper,rsuper,lctrl", &mods);
    assert(ok);
    assert(mods == (SC_SHORTCUT_MOD_LSUPER
                  | SC_SHORTCUT_MOD_RSUPER
                  | SC_SHORTCUT_MOD_LCTRL));

    ok = sc_parse_shortcut_mods("", &mods);
    assert(!ok);

    ok = sc_parse_shortcut_mods("lctrl+", &mods);
    assert(!ok);

    ok = sc_parse_shortcut_mods("lctrl,", &mods);
    assert(!ok);

    ok = sc_parse_shortcut_mods(",lctrl", &mods);
    assert(!ok);

    ok = sc_parse_shortcut_mods("lctrl,,rctrl", &mods);
    assert(!ok);
}

int main(int argc, char *argv[]) {
    (void) argc;
    (void) argv;

    test_flag_version();
    test_flag_help();
    test_options();
    test_options2();
    test_list_options();
    test_vd_enable_freeform();
    test_vd_enable_freeform_invalid_options();
    test_parse_shortcut_mods();
    return 0;
}
