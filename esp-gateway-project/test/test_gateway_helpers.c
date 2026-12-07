/*
 * Helpers from gateway.c, copied out unchanged by tools/extract.py: the log-safe
 * rendering of received payloads (the log is embedded in the web page and sent on MQTT).
 */
#include <stdbool.h>
#include <stdint.h>
#include "test.h"

TEST_DEFINE_GLOBALS

#include "gateway_helpers.inc"

static char out[72];

static const char *fmt(const void *data, size_t len) {
    memset(out, 'X', sizeof(out));
    format_payload_for_log((const uint8_t *)data, len, out, sizeof(out));
    return out;
}

static bool is_clean(const char *s) {
    for (; *s; s++) if (*s < 0x20 || *s > 0x7E) return false;
    return true;
}

static void test_payload_text(void) {
    CHECK_STR(fmt("Hello", 5), "\"Hello\"");
    CHECK_STR(fmt("A->B #1", 7), "\"A->B #1\"");
    CHECK_STR(fmt(" ~", 2), "\" ~\"");                     /* printable range edges */
    CHECK_STR(fmt("", 0), "\"\"");
}

static void test_payload_binary_as_hex(void) {
    static const uint8_t bin[] = { 0x00, 0xFF, 0x01, 0x02, 0x80, 0x0A, 0xFE, 0x00 };
    CHECK_STR(fmt(bin, sizeof(bin)), "00FF0102800AFE00");    /* zero bytes don't cut it short */
    CHECK_STR(fmt("Hi\n", 3), "48690A");                     /* one control char -> hex */
    CHECK_STR(fmt("Hi\x7F", 3), "48697F");                   /* DEL is not printable */
    CHECK_STR(fmt("\x92" "5", 2), "9235");                   /* the noise byte seen on hardware */
}

static void test_payload_truncation(void) {
    uint8_t big[255];
    for (int i = 0; i < 255; i++) big[i] = (uint8_t)i;
    fmt(big, sizeof(big));
    CHECK_INT(strlen(out), 71);                              /* fills the buffer, no overflow */
    CHECK(strncmp(out, "000102030405", 12) == 0);
    CHECK(strcmp(out + strlen(out) - 3, "...") == 0);
    CHECK(is_clean(out));

    char text[255];
    memset(text, 'a', sizeof(text));
    fmt(text, sizeof(text));
    CHECK_INT(strlen(out), 71);
    CHECK_INT(out[0], '"');
    CHECK(strcmp(out + strlen(out) - 4, "\"...") == 0);

    /* Exactly at the limit: fits without "..." */
    fmt(text, 69);                                           /* 69 + 2 quotes = 71 */
    CHECK_INT(strlen(out), 71);
    CHECK(strstr(out, "...") == NULL);
    fmt(text, 70);
    CHECK(strstr(out, "...") != NULL);
    CHECK(strlen(out) <= 71);
    fmt(big + 1, 35);                                        /* 35 bytes = 70 hex chars */
    CHECK_INT(strlen(out), 70);
    CHECK(strstr(out, "...") == NULL);
    fmt(big + 1, 36);
    CHECK(strstr(out, "...") != NULL);
    CHECK(strlen(out) <= 71);
}

static void test_payload_every_length_and_byte(void) {
    /* Every length 0..255 of random bytes, and of printable text: always terminated,
     * within the buffer, printable only. */
    uint8_t buf[255];
    unsigned seed = 1;
    for (size_t len = 0; len <= 255; len++) {
        for (size_t i = 0; i < len; i++) { seed = seed * 1103515245u + 12345u; buf[i] = (uint8_t)(seed >> 16); }
        fmt(buf, len);
        CHECK(memchr(out, '\0', sizeof(out)) != NULL);
        CHECK(is_clean(out));
        for (size_t i = 0; i < len; i++) buf[i] = (uint8_t)(0x20 + (i % 95));
        fmt(buf, len);
        CHECK(memchr(out, '\0', sizeof(out)) != NULL);
        CHECK(is_clean(out));
    }
}

static void test_payload_small_buffers(void) {
    char small[8];
    for (size_t n = 0; n <= sizeof(small); n++) {
        memset(small, 'X', sizeof(small));
        format_payload_for_log((const uint8_t *)"\x01\x02\x03\x04\x05", 5, small, n);
        if (n > 0) CHECK(memchr(small, '\0', n) != NULL);            /* terminated */
        for (size_t i = n; i < sizeof(small); i++) CHECK_INT(small[i], 'X');  /* nothing written past n */
    }
    format_payload_for_log((const uint8_t *)"Hello", 5, small, sizeof(small));
    CHECK_STR(small, "\"Hello\"");                                 /* 7 chars: just fits */
    format_payload_for_log((const uint8_t *)"Hello!", 6, small, sizeof(small));
    CHECK_STR(small, "\"He\"...");
}

int main(void) {
    RUN(test_payload_text);
    RUN(test_payload_binary_as_hex);
    RUN(test_payload_truncation);
    RUN(test_payload_every_length_and_byte);
    RUN(test_payload_small_buffers);
    return TEST_SUMMARY("gateway helpers");
}
