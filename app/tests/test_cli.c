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

static void test_parse_cleanup_skip_mask(void) {
    uint8_t mask;
    bool ok;

    // Single name
    ok = sc_parse_cleanup_skip_mask("screen-power", &mask);
    assert(ok);
    assert(mask == SC_CLEANUP_SKIP_SCREEN_POWER);

    ok = sc_parse_cleanup_skip_mask("stay-awake", &mask);
    assert(ok);
    assert(mask == SC_CLEANUP_SKIP_STAY_AWAKE);

    // Multiple names
    ok = sc_parse_cleanup_skip_mask("screen-power,stay-awake", &mask);
    assert(ok);
    assert(mask == (SC_CLEANUP_SKIP_SCREEN_POWER | SC_CLEANUP_SKIP_STAY_AWAKE));

    // All names
    ok = sc_parse_cleanup_skip_mask(
            "screen-power,stay-awake,show-touches,screen-off-timeout,"
            "display-ime-policy,server-binary", &mask);
    assert(ok);
    assert(mask == (SC_CLEANUP_SKIP_SCREEN_POWER
                  | SC_CLEANUP_SKIP_STAY_AWAKE
                  | SC_CLEANUP_SKIP_SHOW_TOUCHES
                  | SC_CLEANUP_SKIP_SCREEN_OFF_TIMEOUT
                  | SC_CLEANUP_SKIP_DISPLAY_IME_POLICY
                  | SC_CLEANUP_SKIP_SERVER_BINARY));

    // Duplicate names are deterministic (same mask as the single name)
    ok = sc_parse_cleanup_skip_mask("stay-awake,stay-awake", &mask);
    assert(ok);
    assert(mask == SC_CLEANUP_SKIP_STAY_AWAKE);

    // Unknown name rejected
    ok = sc_parse_cleanup_skip_mask("unknown", &mask);
    assert(!ok);

    ok = sc_parse_cleanup_skip_mask("screen-power,unknown", &mask);
    assert(!ok);

    // Empty value / empty entries rejected
    ok = sc_parse_cleanup_skip_mask("", &mask);
    assert(!ok);

    ok = sc_parse_cleanup_skip_mask("stay-awake,", &mask);
    assert(!ok);

    ok = sc_parse_cleanup_skip_mask(",stay-awake", &mask);
    assert(!ok);

    ok = sc_parse_cleanup_skip_mask("stay-awake,,screen-power", &mask);
    assert(!ok);

    // Short aliases
    ok = sc_parse_cleanup_skip_mask("S", &mask);
    assert(ok);
    assert(mask == SC_CLEANUP_SKIP_SCREEN_POWER);

    ok = sc_parse_cleanup_skip_mask("w", &mask);
    assert(ok);
    assert(mask == SC_CLEANUP_SKIP_STAY_AWAKE);

    ok = sc_parse_cleanup_skip_mask("t", &mask);
    assert(ok);
    assert(mask == SC_CLEANUP_SKIP_SHOW_TOUCHES);

    // Concatenated short aliases
    ok = sc_parse_cleanup_skip_mask("Sw", &mask);
    assert(ok);
    assert(mask == (SC_CLEANUP_SKIP_SCREEN_POWER | SC_CLEANUP_SKIP_STAY_AWAKE));

    ok = sc_parse_cleanup_skip_mask("St", &mask);
    assert(ok);
    assert(mask == (SC_CLEANUP_SKIP_SCREEN_POWER | SC_CLEANUP_SKIP_SHOW_TOUCHES));

    ok = sc_parse_cleanup_skip_mask("S,w,t", &mask);
    assert(ok);
    assert(mask == (SC_CLEANUP_SKIP_SCREEN_POWER
                  | SC_CLEANUP_SKIP_STAY_AWAKE
                  | SC_CLEANUP_SKIP_SHOW_TOUCHES));

    // Mixed long names and short aliases
    ok = sc_parse_cleanup_skip_mask("S,stay-awake", &mask);
    assert(ok);
    assert(mask == (SC_CLEANUP_SKIP_SCREEN_POWER | SC_CLEANUP_SKIP_STAY_AWAKE));

    ok = sc_parse_cleanup_skip_mask("screen-power,w", &mask);
    assert(ok);
    assert(mask == (SC_CLEANUP_SKIP_SCREEN_POWER | SC_CLEANUP_SKIP_STAY_AWAKE));

    ok = sc_parse_cleanup_skip_mask("server-binary,S", &mask);
    assert(ok);
    assert(mask == (SC_CLEANUP_SKIP_SERVER_BINARY
                  | SC_CLEANUP_SKIP_SCREEN_POWER));

    // Duplicate short aliases are deterministic
    ok = sc_parse_cleanup_skip_mask("SS", &mask);
    assert(ok);
    assert(mask == SC_CLEANUP_SKIP_SCREEN_POWER);

    ok = sc_parse_cleanup_skip_mask("S,S", &mask);
    assert(ok);
    assert(mask == SC_CLEANUP_SKIP_SCREEN_POWER);

    // Short aliases are case-sensitive; an unknown character fails the item
    ok = sc_parse_cleanup_skip_mask("s", &mask);
    assert(!ok);

    ok = sc_parse_cleanup_skip_mask("W", &mask);
    assert(!ok);

    ok = sc_parse_cleanup_skip_mask("T", &mask);
    assert(!ok);

    ok = sc_parse_cleanup_skip_mask("Sx", &mask);
    assert(!ok);

    ok = sc_parse_cleanup_skip_mask("Sw,s", &mask);
    assert(!ok);
}

static void test_no_cleanup_bare(void) {
    struct scrcpy_cli_args args = {
        .opts = scrcpy_options_default,
        .help = false,
        .version = false,
    };

    char *argv[] = {"scrcpy", "--no-cleanup"};

    bool ok = scrcpy_init_from_argv(&args, ARRAY_LEN(argv), argv);
    assert(ok);

    const struct scrcpy_options *opts = &args.opts;
    // Bare --no-cleanup disables the whole cleanup, no individual skip
    assert(!opts->cleanup);
    assert(opts->cleanup_skip_mask == 0);
}

static void test_no_cleanup_selective(void) {
    struct scrcpy_cli_args args = {
        .opts = scrcpy_options_default,
        .help = false,
        .version = false,
    };

    char *argv[] = {"scrcpy", "--no-cleanup=screen-power,stay-awake"};

    bool ok = scrcpy_init_from_argv(&args, ARRAY_LEN(argv), argv);
    assert(ok);

    const struct scrcpy_options *opts = &args.opts;
    // Cleanup still runs, but the two operations are skipped
    assert(opts->cleanup);
    assert(opts->cleanup_skip_mask
            == (SC_CLEANUP_SKIP_SCREEN_POWER | SC_CLEANUP_SKIP_STAY_AWAKE));
}

static void test_no_cleanup_short_aliases(void) {
    struct scrcpy_cli_args args = {
        .opts = scrcpy_options_default,
        .help = false,
        .version = false,
    };

    char *argv[] = {"scrcpy", "--no-cleanup=S,w"};

    bool ok = scrcpy_init_from_argv(&args, ARRAY_LEN(argv), argv);
    assert(ok);

    const struct scrcpy_options *opts = &args.opts;
    assert(opts->cleanup);
    assert(opts->cleanup_skip_mask
            == (SC_CLEANUP_SKIP_SCREEN_POWER | SC_CLEANUP_SKIP_STAY_AWAKE));
}

static void test_no_cleanup_does_not_consume_next_arg(void) {
    struct scrcpy_cli_args args = {
        .opts = scrcpy_options_default,
        .help = false,
        .version = false,
    };

    // The optional argument of --no-cleanup must not swallow the following
    // option; bare --no-cleanup keeps its old meaning here.
    char *argv[] = {"scrcpy", "--no-cleanup", "--no-control"};

    bool ok = scrcpy_init_from_argv(&args, ARRAY_LEN(argv), argv);
    assert(ok);

    const struct scrcpy_options *opts = &args.opts;
    assert(!opts->control);
    assert(!opts->cleanup);
    assert(opts->cleanup_skip_mask == 0);
}

static void test_no_cleanup_rejects_unknown(void) {
    struct scrcpy_cli_args args = {
        .opts = scrcpy_options_default,
        .help = false,
        .version = false,
    };

    char *argv[] = {"scrcpy", "--no-cleanup=foo"};

    bool ok = scrcpy_init_from_argv(&args, ARRAY_LEN(argv), argv);
    assert(!ok);
}

static void test_no_cleanup_rejects_invalid_list(void) {
    struct scrcpy_cli_args args = {
        .opts = scrcpy_options_default,
    };
    char *argv_empty_value[] = {"scrcpy", "--no-cleanup="};
    bool ok = scrcpy_init_from_argv(&args, ARRAY_LEN(argv_empty_value),
                                    argv_empty_value);
    assert(!ok);

    struct scrcpy_cli_args args2 = {
        .opts = scrcpy_options_default,
    };
    char *argv_empty_entry[] = {"scrcpy", "--no-cleanup=stay-awake,"};
    ok = scrcpy_init_from_argv(&args2, ARRAY_LEN(argv_empty_entry),
                               argv_empty_entry);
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
    test_parse_shortcut_mods();
    test_parse_cleanup_skip_mask();
    test_no_cleanup_bare();
    test_no_cleanup_selective();
    test_no_cleanup_short_aliases();
    test_no_cleanup_does_not_consume_next_arg();
    test_no_cleanup_rejects_unknown();
    test_no_cleanup_rejects_invalid_list();
    return 0;
}
