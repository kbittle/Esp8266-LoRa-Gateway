/* jsonw.c (unchanged): the JSON writer used for every MQTT and web API payload. */
#include <limits.h>
#include "test.h"
#include "jsonw.h"

TEST_DEFINE_GLOBALS

static char buf[512];
static jw_t w;

static void start(size_t cap) { jw_init(&w, buf, cap); }

static void test_empty_object(void) {
    start(sizeof(buf));
    jw_obj_begin(&w, NULL);
    jw_obj_end(&w);
    CHECK_STR(jw_result(&w), "{}");
}

static void test_all_value_types(void) {
    start(sizeof(buf));
    jw_obj_begin(&w, NULL);
    jw_str(&w, "s", "x");
    jw_int(&w, "i", -42);
    jw_uint(&w, "u", 4000000000UL);
    jw_bool(&w, "t", true);
    jw_bool(&w, "f", false);
    jw_null(&w, "n");
    jw_str(&w, "sn", NULL);
    jw_strn(&w, "part", "abcdef", 3);
    jw_obj_end(&w);
    CHECK_STR(jw_result(&w),
              "{\"s\":\"x\",\"i\":-42,\"u\":4000000000,\"t\":true,\"f\":false,\"n\":null,\"sn\":null,\"part\":\"abc\"}");
}

static void test_integer_limits(void) {
    start(sizeof(buf));
    jw_arr_begin(&w, NULL);
    jw_int(&w, NULL, LONG_MIN);
    jw_int(&w, NULL, LONG_MAX);
    jw_uint(&w, NULL, 0);
    jw_uint(&w, NULL, ULONG_MAX);
    jw_arr_end(&w);
    char expect[128];
    snprintf(expect, sizeof(expect), "[%ld,%ld,0,%lu]", LONG_MIN, LONG_MAX, ULONG_MAX);
    CHECK_STR(jw_result(&w), expect);
}

static void test_nesting_and_commas(void) {
    start(sizeof(buf));
    jw_obj_begin(&w, NULL);
    jw_int(&w, "a", 1);
    jw_obj_begin(&w, "o");
    jw_obj_end(&w);
    jw_arr_begin(&w, "arr");
    jw_int(&w, NULL, 1);
    jw_obj_begin(&w, NULL);
    jw_str(&w, "k", "v");
    jw_obj_end(&w);
    jw_arr_begin(&w, NULL);
    jw_arr_end(&w);
    jw_arr_end(&w);
    jw_int(&w, "z", 2);
    jw_obj_end(&w);
    CHECK_STR(jw_result(&w), "{\"a\":1,\"o\":{},\"arr\":[1,{\"k\":\"v\"},[]],\"z\":2}");
}

static void test_escaping(void) {
    start(sizeof(buf));
    jw_obj_begin(&w, NULL);
    jw_str(&w, "q", "say \"hi\"");
    jw_str(&w, "b", "C:\\path");
    jw_str(&w, "ws", "a\nb\rc\td");
    jw_str(&w, "ctl", "\x01\x1f");
    jw_str(&w, "k\"ey", "v");
    jw_str(&w, "utf8", "\xc2\xb0" "C");          /* passed through unchanged */
    jw_str(&w, "slash", "a/b");
    jw_obj_end(&w);
    CHECK_STR(jw_result(&w),
              "{\"q\":\"say \\\"hi\\\"\",\"b\":\"C:\\\\path\",\"ws\":\"a\\nb\\rc\\td\","
              "\"ctl\":\"\\u0001\\u001f\",\"k\\\"ey\":\"v\",\"utf8\":\"\xc2\xb0" "C\",\"slash\":\"a/b\"}");
}

static void test_strn_embedded_nul(void) {
    /* jw_strn writes exactly n bytes: a NUL inside becomes \u0000, not a truncation. */
    start(sizeof(buf));
    jw_arr_begin(&w, NULL);
    jw_strn(&w, NULL, "a\0b", 3);
    jw_arr_end(&w);
    CHECK_STR(jw_result(&w), "[\"a\\u0000b\"]");
}

static void test_exact_fit(void) {
    /* {"a":1} is 7 characters + NUL. */
    start(8);
    jw_obj_begin(&w, NULL);
    jw_int(&w, "a", 1);
    jw_obj_end(&w);
    CHECK_STR(jw_result(&w), "{\"a\":1}");
    start(7);
    jw_obj_begin(&w, NULL);
    jw_int(&w, "a", 1);
    jw_obj_end(&w);
    CHECK(jw_result(&w) == NULL);
}

static void test_overflow_returns_null(void) {
    /* Overflow never yields truncated (invalid) JSON, and nothing is written past cap. */
    for (size_t cap = 0; cap < 40; cap++) {
        char small[64];
        memset(small, 'Z', sizeof(small));
        jw_init(&w, small, cap);
        jw_obj_begin(&w, NULL);
        jw_str(&w, "message", "hello \"world\"");
        jw_int(&w, "n", 12345);
        jw_obj_end(&w);
        const char *r = jw_result(&w);
        const char *full = "{\"message\":\"hello \\\"world\\\"\",\"n\":12345}";
        if (cap > strlen(full)) CHECK_STR(r, full);
        else CHECK(r == NULL);
        for (size_t i = cap; i < sizeof(small); i++) {
            if (small[i] != 'Z') { CHECK(!"wrote past capacity"); break; }
        }
    }
}

static void test_unbalanced_returns_null(void) {
    start(sizeof(buf));
    jw_obj_begin(&w, NULL);
    jw_int(&w, "a", 1);
    CHECK(jw_result(&w) == NULL);              /* not closed */

    start(sizeof(buf));
    jw_obj_begin(&w, NULL);
    jw_obj_end(&w);
    jw_obj_end(&w);                            /* closed twice */
    CHECK(jw_result(&w) == NULL);
}

static void test_depth_limit(void) {
    start(sizeof(buf));
    for (int i = 0; i < JW_MAX_DEPTH; i++) jw_arr_begin(&w, NULL);
    for (int i = 0; i < JW_MAX_DEPTH; i++) jw_arr_end(&w);
    CHECK_STR(jw_result(&w), "[[[[[[[[]]]]]]]]");

    start(sizeof(buf));
    for (int i = 0; i <= JW_MAX_DEPTH; i++) jw_arr_begin(&w, NULL);
    for (int i = 0; i <= JW_MAX_DEPTH; i++) jw_arr_end(&w);
    CHECK(jw_result(&w) == NULL);
}

static void test_reuse_after_init(void) {
    start(sizeof(buf));
    jw_obj_begin(&w, NULL);
    CHECK(jw_result(&w) == NULL);
    start(sizeof(buf));
    jw_arr_begin(&w, NULL);
    jw_arr_end(&w);
    CHECK_STR(jw_result(&w), "[]");
}

static void test_typical_rx_payload(void) {
    /* Shape of the base/rx message. */
    start(sizeof(buf));
    jw_obj_begin(&w, NULL);
    jw_uint(&w, "seq", 12);
    jw_null(&w, "time");
    jw_uint(&w, "uptime", 3600);
    jw_str(&w, "enc", "hex");
    jw_strn(&w, "payload", "48656C6C6F", 10);
    jw_uint(&w, "len", 5);
    jw_int(&w, "rssi", -42);
    jw_int(&w, "snr", -7);
    jw_bool(&w, "crc", true);
    jw_obj_end(&w);
    CHECK_STR(jw_result(&w), "{\"seq\":12,\"time\":null,\"uptime\":3600,\"enc\":\"hex\",\"payload\":\"48656C6C6F\","
                             "\"len\":5,\"rssi\":-42,\"snr\":-7,\"crc\":true}");
}

int main(void) {
    RUN(test_empty_object);
    RUN(test_all_value_types);
    RUN(test_integer_limits);
    RUN(test_nesting_and_commas);
    RUN(test_escaping);
    RUN(test_strn_embedded_nul);
    RUN(test_exact_fit);
    RUN(test_overflow_returns_null);
    RUN(test_unbalanced_returns_null);
    RUN(test_depth_limit);
    RUN(test_reuse_after_init);
    RUN(test_typical_rx_payload);
    return TEST_SUMMARY("jsonw");
}
