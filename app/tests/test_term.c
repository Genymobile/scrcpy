#include "common.h"

#include <assert.h>
#include <stdlib.h>
#include <string.h>

#include "util/term.h"

static void test_sanitize_title_no_control_chars(void) {
    char *sanitized = sc_term_sanitize_title("Pixel 8 Pro");
    assert(sanitized);
    assert(!strcmp(sanitized, "Pixel 8 Pro"));
    free(sanitized);
}

static void test_sanitize_title_strips_escape_sequences(void) {
    // A malicious device name must not be able to terminate the OSC 0
    // sequence and inject another one (here OSC 52, clipboard write)
    char *sanitized =
        sc_term_sanitize_title("Pixel\007\033]52;c;aGVsbG8=\007");
    assert(sanitized);
    assert(!strcmp(sanitized, "Pixel]52;c;aGVsbG8="));
    free(sanitized);
}

static void test_sanitize_title_strips_all_control_chars(void) {
    char title[128];
    size_t len = 0;
    for (int c = 1; c < 128; ++c) {
        title[len++] = (char) c;
    }
    title[len] = '\0';

    char *sanitized = sc_term_sanitize_title(title);
    assert(sanitized);
    // Only printable ASCII (0x20 to 0x7e) must remain
    assert(strlen(sanitized) == 0x7f - 0x20);
    for (const char *s = sanitized; *s; ++s) {
        unsigned char c = (unsigned char) *s;
        assert(c >= 0x20 && c != 0x7f);
    }
    free(sanitized);
}

static void test_sanitize_title_strips_c1_control_chars(void) {
    // U+009D (OSC) and U+009C (ST) encoded in UTF-8
    char *sanitized =
        sc_term_sanitize_title("Pixel\xc2\x9d" "52;c;aGVsbG8=\xc2\x9c");
    assert(sanitized);
    assert(!strcmp(sanitized, "Pixel52;c;aGVsbG8="));
    free(sanitized);

    // U+00A0 (no-break space) is not a control character
    sanitized = sc_term_sanitize_title("Pixel\xc2\xa0" "8");
    assert(sanitized);
    assert(!strcmp(sanitized, "Pixel\xc2\xa0" "8"));
    free(sanitized);

    // A truncated sequence at the end must not be read past
    sanitized = sc_term_sanitize_title("Pixel\xc2");
    assert(sanitized);
    assert(!strcmp(sanitized, "Pixel\xc2"));
    free(sanitized);
}

static void test_sanitize_title_keeps_utf8(void) {
    char *sanitized = sc_term_sanitize_title("Téléphone 📱");
    assert(sanitized);
    assert(!strcmp(sanitized, "Téléphone 📱"));
    free(sanitized);
}

int main(int argc, char *argv[]) {
    (void) argc;
    (void) argv;

    test_sanitize_title_no_control_chars();
    test_sanitize_title_strips_escape_sequences();
    test_sanitize_title_strips_all_control_chars();
    test_sanitize_title_strips_c1_control_chars();
    test_sanitize_title_keeps_utf8();
    return 0;
}
