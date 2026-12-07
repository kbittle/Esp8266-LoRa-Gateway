/*
 * Helpers from webserver.c, copied out unchanged by tools/extract.py (they are static,
 * and the rest of webserver.c needs the SDK's HTTP server): form decoding, frequency
 * parsing/formatting, hex payloads, HTML escaping and template substitution.
 */
#include <ctype.h>
#include <stdlib.h>
#include <sys/types.h>
#include "test.h"
#include "logger.h"
#include "configuration.h"

TEST_DEFINE_GLOBALS

/* --- minimal esp_http_server stand-in: collects the response body --- */
typedef struct {
    char out[16384];
    size_t len;
    int chunks;
    size_t largest_chunk;
} httpd_req_t;
#define HTTPD_RESP_USE_STRLEN -1

static esp_err_t httpd_resp_send_chunk(httpd_req_t *r, const char *buf, ssize_t len) {
    if (len == HTTPD_RESP_USE_STRLEN) len = (ssize_t)strlen(buf);
    if (r->len + (size_t)len >= sizeof(r->out)) return ESP_FAIL;
    memcpy(r->out + r->len, buf, (size_t)len);
    r->len += (size_t)len;
    r->out[r->len] = '\0';
    r->chunks++;
    if ((size_t)len > r->largest_chunk) r->largest_chunk = (size_t)len;
    return ESP_OK;
}

static const char *TAG = "webserver";

#include "web_helpers.inc"

static httpd_req_t req;
static void reset_req(void) { memset(&req, 0, sizeof(req)); }

/* ---- form fields ---- */

static void test_form_get_basic(void) {
    char v[32];
    CHECK_INT(form_get("a=1&b=two&c=", "b", v, sizeof(v)), FORM_OK);
    CHECK_STR(v, "two");
    CHECK_INT(form_get("a=1&b=two&c=", "a", v, sizeof(v)), FORM_OK);
    CHECK_STR(v, "1");
    CHECK_INT(form_get("a=1&b=two&c=", "c", v, sizeof(v)), FORM_OK);
    CHECK_STR(v, "");
    CHECK_INT(form_get("a=1&b=two", "d", v, sizeof(v)), FORM_MISSING);
    CHECK_INT(form_get("", "a", v, sizeof(v)), FORM_MISSING);
    CHECK_INT(form_get("a", "a", v, sizeof(v)), FORM_MISSING);     /* no '=' */
}

static void test_form_get_whole_key_only(void) {
    char v[32];
    CHECK_INT(form_get("crc=1&cr=3", "cr", v, sizeof(v)), FORM_OK);
    CHECK_STR(v, "3");                                            /* not "crc" */
    CHECK_INT(form_get("crc=1", "cr", v, sizeof(v)), FORM_MISSING);
    CHECK_INT(form_get("pa=x&a=1", "a", v, sizeof(v)), FORM_OK);
    CHECK_STR(v, "1");
    /* "&cr=9" inside an encoded value is not a field */
    CHECK_INT(form_get("x=b%26cr%3D9&cr=2", "cr", v, sizeof(v)), FORM_OK);
    CHECK_STR(v, "2");
    CHECK_INT(form_get("a=1&b=2&a=3", "a", v, sizeof(v)), FORM_OK);
    CHECK_STR(v, "1");                                            /* first wins */
}

static void test_form_get_url_decoding(void) {
    char v[64];
    CHECK_INT(form_get("ssid=My+Home%20Net", "ssid", v, sizeof(v)), FORM_OK);
    CHECK_STR(v, "My Home Net");
    CHECK_INT(form_get("p=%26%3D%25%2B%3c%3E", "p", v, sizeof(v)), FORM_OK);
    CHECK_STR(v, "&=%+<>");
    CHECK_INT(form_get("p=%C2%B0C", "p", v, sizeof(v)), FORM_OK);
    CHECK_STR(v, "\xc2\xb0" "C");
    CHECK_INT(form_get("p=100%zz%4", "p", v, sizeof(v)), FORM_OK);   /* malformed escapes kept literally */
    CHECK_STR(v, "100%zz%4");
    CHECK_INT(form_get("p=%", "p", v, sizeof(v)), FORM_OK);
    CHECK_STR(v, "%");
}

static void test_form_get_length_limit(void) {
    char v[6];
    CHECK_INT(form_get("k=12345", "k", v, sizeof(v)), FORM_OK);      /* 5 chars + NUL fits */
    CHECK_STR(v, "12345");
    CHECK_INT(form_get("k=123456", "k", v, sizeof(v)), FORM_TOO_LONG);
    CHECK_STR(v, "");
    CHECK_INT(form_get("k=%41%41%41%41%41", "k", v, sizeof(v)), FORM_OK);   /* limit is on decoded length */
    CHECK_STR(v, "AAAAA");
}

static void test_form_get_int(void) {
    long n = -1;
    CHECK(form_get_int("sf=7", "sf", 7, 12, &n));   CHECK_INT(n, 7);
    CHECK(form_get_int("sf=12", "sf", 7, 12, &n));  CHECK_INT(n, 12);
    n = -1;
    CHECK(!form_get_int("sf=6", "sf", 7, 12, &n));
    CHECK(!form_get_int("sf=13", "sf", 7, 12, &n));
    CHECK(!form_get_int("sf=", "sf", 7, 12, &n));
    CHECK(!form_get_int("sf=7a", "sf", 7, 12, &n));
    CHECK(!form_get_int("sf=7.0", "sf", 7, 12, &n));
    CHECK(!form_get_int("sf=0x7", "sf", 7, 12, &n));
    CHECK(!form_get_int("x=7", "sf", 7, 12, &n));
    CHECK(!form_get_int("p=99999999999999999999", "p", 0, 65535, &n));   /* too long for the field */
    CHECK_INT(n, -1);                                                      /* untouched on failure */
    CHECK(form_get_int("t=-5", "t", -10, 10, &n));  CHECK_INT(n, -5);
    CHECK(form_get_int("p=65535", "p", 6, 65535, &n)); CHECK_INT(n, 65535);
    CHECK(!form_get_int("p=65536", "p", 6, 65535, &n));
}

/* ---- frequency ---- */

static void test_parse_mhz_valid(void) {
    static const struct { const char *s; uint32_t hz; } ok[] = {
        { "915", 915000000 }, { "868.1", 868100000 }, { "868.125", 868125000 },
        { "433.05", 433050000 }, { "915.000001", 915000001 }, { "868.100000", 868100000 },
        { "137", 137000000 }, { "1020", 1020000000 }, { "0915", 915000000 }, { "915.", 915000000 },
    };
    for (size_t i = 0; i < sizeof(ok) / sizeof(ok[0]); i++) {
        uint32_t hz = 0;
        CHECK(parse_mhz(ok[i].s, &hz));
        CHECK_INT(hz, ok[i].hz);
    }
}

static void test_parse_mhz_invalid(void) {
    static const char *bad[] = {
        "", "abc", ".5", "-915", "+915", " 915", "915 ", "915MHz", "915.0.1", "9 15",
        "136", "136.999999", "1021", "10000", "915.0000001", "915e6", "915,1",
    };
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        uint32_t hz = 12345;
        g_test_checks++;
        if (parse_mhz(bad[i], &hz)) {
            g_test_failures++;
            printf("  FAIL parse_mhz(\"%s\") accepted (%u Hz)\n", bad[i], hz);
        }
        CHECK_INT(hz, 12345);                     /* output untouched on failure */
    }
}

static void test_parse_mhz_upper_bound(void) {
    /* The web form documents 137-1020 MHz, but only the whole-MHz part is range-checked,
     * and save_lora_handler does not call config_validate_lora(): "1020.5" is saved,
     * then rejected by the NVS loader on the next boot, which silently reverts the radio
     * to 915 MHz. (POST /api/tx is safe: it validates the result.) */
    uint32_t hz = 0;
    bool accepted = parse_mhz("1020.5", &hz);
    KNOWN_BUG(!accepted, "parse_mhz(\"1020.5\") is accepted (LoRa form saves 1020.5 MHz, reverted on reboot)");
    lora_config_t c = LORA_CONFIG_DEFAULT();
    c.frequency_hz = hz;
    CHECK(!accepted || config_validate_lora(&c) != NULL);   /* the validator does catch it */
}

static void test_format_freq_mhz(void) {
    static const struct { uint32_t hz; const char *s; } cases[] = {
        { 915000000, "915" }, { 868100000, "868.1" }, { 868125000, "868.125" },
        { 433050000, "433.05" }, { 915000001, "915.000001" }, { 100000000, "100" },
        { 1020000000, "1020" }, { 137000000, "137" }, { 0, "0" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        char out[24];
        format_freq_mhz(out, sizeof(out), cases[i].hz);
        CHECK_STR(out, cases[i].s);
    }
}

static void test_frequency_round_trip(void) {
    /* What the page shows must parse back to the same frequency. */
    for (uint32_t hz = 137000000; hz <= 1020000000; hz += 7654321) {
        char out[24];
        uint32_t back = 0;
        format_freq_mhz(out, sizeof(out), hz);
        CHECK(parse_mhz(out, &back));
        CHECK_INT(back, hz);
    }
}

/* ---- hex payloads ---- */

static void test_hex_val(void) {
    CHECK_INT(hex_val('0'), 0);  CHECK_INT(hex_val('9'), 9);
    CHECK_INT(hex_val('a'), 10); CHECK_INT(hex_val('f'), 15);
    CHECK_INT(hex_val('A'), 10); CHECK_INT(hex_val('F'), 15);
    CHECK_INT(hex_val('g'), -1); CHECK_INT(hex_val(' '), -1);
    CHECK_INT(hex_val('\0'), -1); CHECK_INT(hex_val('/'), -1); CHECK_INT(hex_val(':'), -1);
}

static void test_hex_encode(void) {
    char out[16];
    const uint8_t in[] = { 0x00, 0x0f, 0xa5, 0xff };
    hex_encode(in, 4, out);
    CHECK_STR(out, "000FA5FF");
    hex_encode(in, 0, out);
    CHECK_STR(out, "");
}

static void test_hex_decode_str(void) {
    uint8_t out[255];
    size_t n = 99;
    CHECK(hex_decode_str("48656C6c6F", out, sizeof(out), &n));
    CHECK_INT(n, 5);
    CHECK_MEM(out, "Hello", 5);
    CHECK(hex_decode_str("48 65\t6C\n6C  6F ", out, sizeof(out), &n));   /* whitespace between bytes */
    CHECK_INT(n, 5);
    CHECK_MEM(out, "Hello", 5);
    CHECK(hex_decode_str("", out, sizeof(out), &n));
    CHECK_INT(n, 0);
    CHECK(hex_decode_str("   ", out, sizeof(out), &n));
    CHECK_INT(n, 0);
    CHECK(!hex_decode_str("4", out, sizeof(out), &n));                  /* half a byte */
    CHECK(!hex_decode_str("486", out, sizeof(out), &n));
    CHECK(!hex_decode_str("4 8", out, sizeof(out), &n));                /* split byte */
    CHECK(!hex_decode_str("zz", out, sizeof(out), &n));
    CHECK(!hex_decode_str("0x48", out, sizeof(out), &n));
    CHECK(!hex_decode_str("4g", out, sizeof(out), &n));
}

static void test_hex_decode_capacity(void) {
    char s[2 * 256 + 1];
    uint8_t out[256];
    size_t n = 0;
    for (int i = 0; i < 256; i++) snprintf(&s[2 * i], 3, "%02X", i);
    s[2 * 255] = '\0';
    CHECK(hex_decode_str(s, out, 255, &n));                                /* 255 bytes: max LoRa payload */
    CHECK_INT(n, 255);
    for (int i = 0; i < 255; i++) if (out[i] != i) { CHECK(!"byte mismatch"); break; }
    s[2 * 255] = 'F'; s[2 * 255 + 1] = 'F'; s[2 * 256] = '\0';
    CHECK(!hex_decode_str(s, out, 255, &n));                               /* 256 bytes rejected */
}

static void test_hex_round_trip(void) {
    uint8_t in[255], back[255];
    char hex[2 * 255 + 1];
    for (int i = 0; i < 255; i++) in[i] = (uint8_t)(i * 37 + 11);
    hex_encode(in, 255, hex);
    size_t n = 0;
    CHECK(hex_decode_str(hex, back, sizeof(back), &n));
    CHECK_INT(n, 255);
    CHECK_MEM(back, in, 255);
}

/* ---- HTML escaping and the page template ---- */

static void test_send_escaped(void) {
    reset_req();
    send_escaped(&req, "<script>alert(\"x\" & 'y')</script>");
    CHECK_STR(req.out, "&lt;script&gt;alert(&quot;x&quot; &amp; &#39;y&#39;)&lt;/script&gt;");
    reset_req();
    send_escaped(&req, "");
    CHECK_INT(req.len, 0);
    CHECK_INT(req.chunks, 0);
    reset_req();
    send_escaped(&req, "plain text 123");
    CHECK_STR(req.out, "plain text 123");
}

static void test_send_escaped_long(void) {
    /* Longer than the staging buffer, with escapes straddling every chunk boundary. */
    char in[2000], expect[8000];
    size_t e = 0;
    for (int i = 0; i < (int)sizeof(in) - 1; i++) {
        in[i] = "ab<&\"'>"[i % 7];
        const char *rep = in[i] == '<' ? "&lt;" : in[i] == '>' ? "&gt;" : in[i] == '&' ? "&amp;" :
                          in[i] == '"' ? "&quot;" : in[i] == '\'' ? "&#39;" : NULL;
        if (rep) { strcpy(&expect[e], rep); e += strlen(rep); } else expect[e++] = in[i];
    }
    in[sizeof(in) - 1] = '\0';
    expect[e] = '\0';
    reset_req();
    send_escaped(&req, in);
    CHECK_STR(req.out, expect);
    CHECK(req.largest_chunk <= SEND_BUF_SIZE);
    CHECK(req.chunks > 1);
}

static void test_send_raw_chunks(void) {
    char in[1000];
    memset(in, 'x', sizeof(in));
    reset_req();
    send_raw(&req, in, sizeof(in));
    CHECK_INT(req.len, sizeof(in));
    CHECK(req.largest_chunk <= SEND_BUF_SIZE);
    CHECK_INT(req.chunks, (sizeof(in) + SEND_BUF_SIZE - 1) / SEND_BUF_SIZE);
}

static void test_template_substitution(void) {
    const char *tpl = "<p>%NAME%</p><input value=\"%VAL%\">%RAW%|%EMPTY%|end";
    const char *cur = tpl, *end = tpl + strlen(tpl);
    reset_req();
    send_template_chunk(&req, &cur, end, "%NAME%", "Tom & \"Jerry\"", true);
    send_template_chunk(&req, &cur, end, "%VAL%", "\"><script>", true);
    send_template_chunk(&req, &cur, end, "%RAW%", "<b>ok</b>", false);
    send_template_chunk(&req, &cur, end, "%EMPTY%", "", true);
    send_raw(&req, cur, (size_t)(end - cur));
    CHECK_STR(req.out, "<p>Tom &amp; &quot;Jerry&quot;</p><input value=\"&quot;&gt;&lt;script&gt;\"><b>ok</b>||end");
}

static void test_template_missing_token(void) {
    const char *tpl = "a %X% b";
    const char *cur = tpl, *end = tpl + strlen(tpl);
    reset_req();
    CHECK(!send_until_token(&req, &cur, end, "%Y%"));
    CHECK(cur == tpl);                                    /* cursor unchanged */
    CHECK_INT(req.len, 0);
    CHECK(send_until_token(&req, &cur, end, "%X%"));
    CHECK_STR(req.out, "a ");
    CHECK_STR(cur, " b");
}

static void test_template_token_beyond_end(void) {
    /* A token after `end` must not be used (the template is not NUL-terminated on the device). */
    const char *tpl = "abc %X% def";
    const char *cur = tpl, *end = tpl + 3;
    reset_req();
    CHECK(!send_until_token(&req, &cur, end, "%X%"));
}

/* Setup access point: turned off only after the window, with an IP and no AP clients. */
static void test_setup_ap_window(void) {
    CHECK_INT(SETUP_AP_WINDOW_MS, 5 * 60 * 1000);
}

static void test_setup_ap_should_stop(void) {
    for (int ap_on = 0; ap_on <= 1; ap_on++)
        for (int window_over = 0; window_over <= 1; window_over++)
            for (int has_ip = 0; has_ip <= 1; has_ip++)
                for (int clients = -1; clients <= 4; clients++) {
                    bool expect = ap_on && window_over && has_ip && clients <= 0;
                    CHECK_INT(setup_ap_should_stop(ap_on, window_over, has_ip, clients), expect);
                }
    /* The cases that matter, spelled out. */
    CHECK(!setup_ap_should_stop(true, false, true, 0));   /* still inside the window */
    CHECK(!setup_ap_should_stop(true, true, false, 0));   /* no network: keep it for setup */
    CHECK(!setup_ap_should_stop(true, true, true, 1));    /* don't cut off a phone mid-setup */
    CHECK(!setup_ap_should_stop(false, true, true, 0));   /* already off: no second set_mode */
    CHECK(setup_ap_should_stop(true, true, true, 0));
}

int main(void) {
    RUN(test_form_get_basic);
    RUN(test_form_get_whole_key_only);
    RUN(test_form_get_url_decoding);
    RUN(test_form_get_length_limit);
    RUN(test_form_get_int);
    RUN(test_parse_mhz_valid);
    RUN(test_parse_mhz_invalid);
    RUN(test_parse_mhz_upper_bound);
    RUN(test_format_freq_mhz);
    RUN(test_frequency_round_trip);
    RUN(test_hex_val);
    RUN(test_hex_encode);
    RUN(test_hex_decode_str);
    RUN(test_hex_decode_capacity);
    RUN(test_hex_round_trip);
    RUN(test_send_escaped);
    RUN(test_send_escaped_long);
    RUN(test_send_raw_chunks);
    RUN(test_template_substitution);
    RUN(test_template_missing_token);
    RUN(test_template_token_beyond_end);
    RUN(test_setup_ap_window);
    RUN(test_setup_ap_should_stop);
    return TEST_SUMMARY("web helpers");
}
