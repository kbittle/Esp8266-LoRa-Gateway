/*
 * Helpers from mqtt_manager.c, copied out unchanged by tools/extract.py: the hex decoder
 * for base/tx payloads and the names published in base/rx and base/config.
 */
#include <ctype.h>
#include "test.h"
#include "configuration.h"

TEST_DEFINE_GLOBALS

#include "mqtt_helpers.inc"

static void test_hex_decode(void) {
    uint8_t out[255];
    size_t n = 0;
    CHECK(hex_decode("48656c6C6F", out, sizeof(out), &n));
    CHECK_INT(n, 5);
    CHECK_MEM(out, "Hello", 5);
    CHECK(hex_decode("", out, sizeof(out), &n));
    CHECK_INT(n, 0);
    CHECK(hex_decode("00ff", out, sizeof(out), &n));
    CHECK_INT(out[0], 0x00);
    CHECK_INT(out[1], 0xff);
    CHECK(!hex_decode("abc", out, sizeof(out), &n));           /* odd length */
    CHECK(!hex_decode("zz", out, sizeof(out), &n));
    CHECK(!hex_decode("48 65", out, sizeof(out), &n));         /* MQTT payloads have no spaces */
    CHECK(!hex_decode("0x48", out, sizeof(out), &n));
    CHECK(!hex_decode("4g", out, sizeof(out), &n));
    CHECK(!hex_decode("g4", out, sizeof(out), &n));
}

static void test_hex_decode_capacity(void) {
    char s[2 * 256 + 1];
    uint8_t out[256];
    size_t n = 0;
    for (int i = 0; i < 256; i++) snprintf(&s[2 * i], 3, "%02x", (i * 13) & 0xff);
    s[2 * 255] = '\0';
    CHECK(hex_decode(s, out, 255, &n));
    CHECK_INT(n, 255);
    for (int i = 0; i < 255; i++) if (out[i] != ((i * 13) & 0xff)) { CHECK(!"byte mismatch"); break; }
    snprintf(&s[2 * 255], 3, "aa");
    CHECK(!hex_decode(s, out, 255, &n));                       /* 256 bytes */
}

static void test_cr_name(void) {
    CHECK_STR(cr_name(1), "4/5");
    CHECK_STR(cr_name(2), "4/6");
    CHECK_STR(cr_name(3), "4/7");
    CHECK_STR(cr_name(4), "4/8");
    CHECK_STR(cr_name(0), "?");
    CHECK_STR(cr_name(5), "?");
    CHECK_STR(cr_name(255), "?");
}

static void test_led_mode_name(void) {
    CHECK_STR(led_mode_name(LED_MODE_OFF), "off");
    CHECK_STR(led_mode_name(LED_MODE_SOLID), "solid");
    CHECK_STR(led_mode_name(LED_MODE_RAINBOW), "rainbow");
}

int main(void) {
    RUN(test_hex_decode);
    RUN(test_hex_decode_capacity);
    RUN(test_cr_name);
    RUN(test_led_mode_name);
    return TEST_SUMMARY("mqtt helpers");
}
