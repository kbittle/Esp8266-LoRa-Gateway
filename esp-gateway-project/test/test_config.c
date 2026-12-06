/*
 * configuration.c (unchanged) against the in-memory NVS in mocks/mock_nvs.c.
 *
 * configuration.c keeps its state in static variables, so a "reboot" runs the next step
 * in a forked child of a parent that never touched them: every boot starts from the
 * compiled-in defaults and only what was persisted to the mock NVS (kept in a file
 * between boots) carries over - exactly like the device.
 */
#include <stdlib.h>
#include <unistd.h>
#include <sys/wait.h>
#include <sys/mman.h>
#include "test.h"
#include "mocks.h"
#include "configuration.h"
#include "nvs.h"

TEST_DEFINE_GLOBALS

static char s_nvs_file[256];
static int *s_child_checks;   /* shared with forked boots so their checks are counted */

/* Run fn as one boot of the device; returns after the child exits. */
static void boot(void (*fn)(void)) {
    fflush(stdout);
    int checks_before = g_test_checks;
    pid_t pid = fork();
    if (pid == 0) {
        mock_nvs_load_file(s_nvs_file);
        g_test_failures = 0;
        config_init();
        fn();
        CHECK_INT(g_mock_mutex_depth, 0);           /* every LOCK() has its UNLOCK() */
        CHECK_INT(g_mock_nvs_open_handles, 0);      /* every nvs_open() has its nvs_close() */
        mock_nvs_save_file(s_nvs_file);
        *s_child_checks += g_test_checks - checks_before;
        fflush(stdout);
        _exit(g_test_failures > 255 ? 255 : g_test_failures);
    }
    int status = 0;
    waitpid(pid, &status, 0);
    if (!WIFEXITED(status)) {
        g_test_failures++;
        printf("  FAIL [%s] boot crashed (signal %d)\n", g_test_name, WIFSIGNALED(status) ? WTERMSIG(status) : 0);
    } else {
        g_test_failures += WEXITSTATUS(status);
    }
}

static void factory_fresh(void) { unlink(s_nvs_file); }

/* ---- first boot ---- */

static void check_defaults(void) {
    mqtt_config_t m;
    config_get_mqtt(&m);
    CHECK_STR(m.gateway_id, "gw-97c964");            /* last 3 MAC bytes */
    CHECK_STR(m.client_id, "lora-gw-97c964");
    CHECK_STR(m.broker, "192.168.1.100");
    CHECK_INT(m.port, 1883);
    CHECK_STR(m.topic_prefix, "lora");
    CHECK_STR(m.username, "");
    CHECK(!m.ha_discovery);
    CHECK_INT(m.payload_format, PAYLOAD_FORMAT_HEX);
    CHECK(!m.connected);
    CHECK(config_validate_mqtt(&m) == NULL);

    lora_config_t l;
    config_get_lora(&l);
    CHECK_INT(l.frequency_hz, 915000000);
    CHECK_INT(l.power_dbm, 2);
    CHECK_INT(l.sf, LORA_SF7);
    CHECK_INT(l.bw, LORA_BW_125_KHZ);
    CHECK_INT(l.cr, LORA_CR_4_5);
    CHECK_INT(l.preamble_length, 8);
    CHECK(l.crc_on);
    CHECK(config_validate_lora(&l) == NULL);

    led_config_t led;
    config_get_led(&led);
    CHECK_INT(led.mode, LED_MODE_RAINBOW);
    CHECK_INT(led.brightness, 10);
    CHECK(config_validate_led(&led) == NULL);

    wifi_config_state_t w;
    config_get_wifi(&w);
    CHECK_STR(w.sta_ssid, "");
    CHECK_STR(w.ip_addr, "0.0.0.0");
    CHECK(!w.sta_connected);

    CHECK_STR(config_mac_suffix(), "97c964");
    CHECK_STR(config_mac_str(), "c8:c9:a3:97:c9:64");
}

static void boot_defaults_no_writes(void) {
    check_defaults();
    CHECK_INT(g_mock_nvs_writes, 0);                 /* booting must not write flash */
}

static void test_first_boot_defaults(void) {
    factory_fresh();
    boot(boot_defaults_no_writes);
}

/* ---- save and reload ---- */

static void boot_save_everything(void) {
    mqtt_config_t m;
    config_get_mqtt(&m);
    snprintf(m.broker, sizeof(m.broker), "broker.example.net");
    m.port = 8883;
    snprintf(m.client_id, sizeof(m.client_id), "client-x");
    snprintf(m.username, sizeof(m.username), "user");
    snprintf(m.password, sizeof(m.password), "p@ss word");
    snprintf(m.gateway_id, sizeof(m.gateway_id), "attic_gw");
    snprintf(m.topic_prefix, sizeof(m.topic_prefix), "home/lora");
    m.ha_discovery = true;
    m.payload_format = PAYLOAD_FORMAT_BASE64;
    config_set_mqtt(&m);

    lora_config_t l;
    config_get_lora(&l);
    l.frequency_hz = 868100000;
    l.power_dbm = 17;
    l.sf = LORA_SF10;
    l.bw = LORA_BW_250_KHZ;
    l.cr = LORA_CR_4_8;
    l.preamble_length = 12;
    l.crc_on = false;
    config_set_lora(&l);

    led_config_t led = { .mode = LED_MODE_SOLID, .brightness = 31, .r = 1, .g = 2, .b = 3 };
    config_set_led(&led);

    wifi_config_state_t w;
    config_get_wifi(&w);
    snprintf(w.sta_ssid, sizeof(w.sta_ssid), "My Network");
    snprintf(w.sta_password, sizeof(w.sta_password), "hunter2");
    config_set_wifi(&w);

    CHECK_INT(g_mock_nvs_rejected_keys, 0);
}

static void boot_check_everything(void) {
    mqtt_config_t m;
    config_get_mqtt(&m);
    CHECK_STR(m.broker, "broker.example.net");
    CHECK_INT(m.port, 8883);                          /* lost before the NVS key length fix */
    CHECK_STR(m.client_id, "client-x");
    CHECK_STR(m.username, "user");
    CHECK_STR(m.password, "p@ss word");
    CHECK_STR(m.gateway_id, "attic_gw");
    CHECK_STR(m.topic_prefix, "home/lora");           /* lost before the NVS key length fix */
    CHECK(m.ha_discovery);
    CHECK_INT(m.payload_format, PAYLOAD_FORMAT_BASE64);

    lora_config_t l;
    config_get_lora(&l);
    CHECK_INT(l.frequency_hz, 868100000);
    CHECK_INT(l.power_dbm, 17);
    CHECK_INT(l.sf, LORA_SF10);
    CHECK_INT(l.bw, LORA_BW_250_KHZ);
    CHECK_INT(l.cr, LORA_CR_4_8);
    CHECK_INT(l.preamble_length, 12);
    CHECK(!l.crc_on);

    led_config_t led;
    config_get_led(&led);
    CHECK_INT(led.mode, LED_MODE_SOLID);
    CHECK_INT(led.brightness, 31);
    CHECK_INT(led.r, 1);
    CHECK_INT(led.g, 2);
    CHECK_INT(led.b, 3);

    wifi_config_state_t w;
    config_get_wifi(&w);
    CHECK_STR(w.sta_ssid, "My Network");
    CHECK_STR(w.sta_password, "hunter2");
}

static void test_settings_survive_reboot(void) {
    factory_fresh();
    boot(boot_save_everything);
    boot(boot_check_everything);
    boot(boot_check_everything);                      /* and a second reboot */
}

static void boot_check_keys(void) {
    /* NVS keys are limited to 15 characters; a longer key makes every nvs_set fail. */
    CHECK(mock_nvs_entry_count() > 0);
    for (int i = 0; i < mock_nvs_entry_count(); i++) {
        const char *k = mock_nvs_entry_key(i);
        g_test_checks++;
        if (strlen(k) > 15) { g_test_failures++; printf("  FAIL key \"%s\" is longer than 15\n", k); }
    }
}

static void test_nvs_keys_valid(void) {
    factory_fresh();
    boot(boot_save_everything);
    boot(boot_check_keys);
}

static void boot_save_max_lengths(void) {
    mqtt_config_t m;
    config_get_mqtt(&m);
    memset(m.broker, 'b', sizeof(m.broker) - 1);      m.broker[sizeof(m.broker) - 1] = '\0';
    memset(m.client_id, 'c', sizeof(m.client_id) - 1); m.client_id[sizeof(m.client_id) - 1] = '\0';
    memset(m.username, 'u', sizeof(m.username) - 1);  m.username[sizeof(m.username) - 1] = '\0';
    memset(m.password, 'p', sizeof(m.password) - 1);  m.password[sizeof(m.password) - 1] = '\0';
    memset(m.gateway_id, 'g', sizeof(m.gateway_id) - 1); m.gateway_id[sizeof(m.gateway_id) - 1] = '\0';
    memset(m.topic_prefix, 't', sizeof(m.topic_prefix) - 1); m.topic_prefix[sizeof(m.topic_prefix) - 1] = '\0';
    config_set_mqtt(&m);
    wifi_config_state_t w;
    config_get_wifi(&w);
    memset(w.sta_ssid, 's', sizeof(w.sta_ssid) - 1);  w.sta_ssid[sizeof(w.sta_ssid) - 1] = '\0';
    memset(w.sta_password, 'w', sizeof(w.sta_password) - 1); w.sta_password[sizeof(w.sta_password) - 1] = '\0';
    config_set_wifi(&w);
}

static void boot_check_max_lengths(void) {
    mqtt_config_t m;
    config_get_mqtt(&m);
    CHECK_INT(strlen(m.broker), sizeof(m.broker) - 1);
    CHECK_INT(strlen(m.client_id), sizeof(m.client_id) - 1);
    CHECK_INT(strlen(m.username), sizeof(m.username) - 1);
    CHECK_INT(strlen(m.password), sizeof(m.password) - 1);
    CHECK_INT(strlen(m.gateway_id), sizeof(m.gateway_id) - 1);
    CHECK_INT(strlen(m.topic_prefix), sizeof(m.topic_prefix) - 1);
    wifi_config_state_t w;
    config_get_wifi(&w);
    CHECK_INT(strlen(w.sta_ssid), sizeof(w.sta_ssid) - 1);
    CHECK_INT(strlen(w.sta_password), sizeof(w.sta_password) - 1);
}

static void test_max_length_strings_survive_reboot(void) {
    factory_fresh();
    boot(boot_save_max_lengths);
    boot(boot_check_max_lengths);
}

/* ---- migration and corrupt data ---- */

static void put_str(const char *key, const char *val) {
    nvs_handle_t h;
    CHECK_INT(nvs_open("gateway_cfg", NVS_READWRITE, &h), ESP_OK);
    CHECK_INT(nvs_set_str(h, key, val), ESP_OK);
    nvs_close(h);
}

static void put_blob(const char *key, const void *data, size_t len) {
    nvs_handle_t h;
    CHECK_INT(nvs_open("gateway_cfg", NVS_READWRITE, &h), ESP_OK);
    CHECK_INT(nvs_set_blob(h, key, data, len), ESP_OK);
    nvs_close(h);
}

static void boot_check_migrated(void) {
    mqtt_config_t m;
    config_get_mqtt(&m);
    CHECK_STR(m.client_id, "lora-gw-97c964");
    CHECK_STR(m.gateway_id, "gw-97c964");
    CHECK_STR(m.broker, "10.1.2.3");                  /* other settings kept */
}

static void test_legacy_ids_migrated(void) {
    /* Old firmware stored fixed IDs that collided between gateways on one broker. */
    factory_fresh();
    mock_nvs_reset();
    put_str("mqtt_client_id", "lora_gateway_01");
    put_str("mqtt_gateway_id", "01");
    put_str("mqtt_broker", "10.1.2.3");
    mock_nvs_save_file(s_nvs_file);
    boot(boot_check_migrated);
}

static void boot_check_lora_default(void) {
    lora_config_t l;
    config_get_lora(&l);
    CHECK_INT(l.sf, LORA_SF7);
    CHECK_INT(l.frequency_hz, 915000000);
    led_config_t led;
    config_get_led(&led);
    CHECK_INT(led.mode, LED_MODE_RAINBOW);
    CHECK_INT(led.brightness, 10);
}

static void test_invalid_blobs_ignored(void) {
    /* A blob that fails validation is ignored and the defaults are kept. */
    factory_fresh();
    mock_nvs_reset();
    lora_config_t l = LORA_CONFIG_DEFAULT();
    l.sf = (lora_sf_t)13;
    put_blob("lora_cfg", &l, sizeof(l));
    led_config_t led = { .mode = (led_mode_t)7, .brightness = 99 };
    put_blob("led_cfg", &led, sizeof(led));
    mock_nvs_save_file(s_nvs_file);
    boot(boot_check_lora_default);
}

static void test_wrong_size_blobs_ignored(void) {
    /* The struct layout changed between firmware versions. */
    factory_fresh();
    mock_nvs_reset();
    uint8_t small[4] = { 1, 2, 3, 4 };
    put_blob("lora_cfg", small, sizeof(small));
    uint8_t big[64];
    memset(big, 0, sizeof(big));
    put_blob("led_cfg", big, sizeof(big));
    mock_nvs_save_file(s_nvs_file);
    boot(boot_check_lora_default);
}

static void test_invalid_port_and_format_ignored(void) {
    factory_fresh();
    mock_nvs_reset();
    nvs_handle_t h;
    nvs_open("gateway_cfg", NVS_READWRITE, &h);
    nvs_set_u16(h, "mqtt_port", 0);
    nvs_set_u8(h, "mqtt_fmt", 9);
    nvs_close(h);
    mock_nvs_save_file(s_nvs_file);
    boot(boot_defaults_no_writes);
}

/* ---- factory reset ---- */

static void boot_factory_reset(void) {
    CHECK_INT(config_factory_reset(), ESP_OK);
    CHECK_INT(mock_nvs_entry_count(), 0);
}

static void test_factory_reset(void) {
    factory_fresh();
    boot(boot_save_everything);
    boot(boot_factory_reset);
    boot(boot_defaults_no_writes);
}

/* ---- runtime behaviour (single boot) ---- */

static void boot_revisions(void) {
    lora_config_t l;
    uint32_t lrev = config_get_lora(&l);
    uint32_t rev = config_get_revision();

    led_config_t led;
    config_get_led(&led);
    config_set_led(&led);
    CHECK_INT(config_get_revision(), rev + 1);
    CHECK_INT(config_get_lora(&l), lrev);             /* LED change does not reconfigure the radio */

    config_set_lora(&l);
    CHECK_INT(config_get_lora(&l), lrev + 1);
    CHECK_INT(config_get_revision(), rev + 2);
}

static void test_revision_counters(void) {
    factory_fresh();
    boot(boot_revisions);
}

static void boot_runtime_status(void) {
    int writes = g_mock_nvs_writes;
    uint32_t rev = config_get_revision();

    config_set_mqtt_connected(true);
    mqtt_config_t m;
    config_get_mqtt(&m);
    CHECK(m.connected);
    m.connected = false;                              /* setters ignore the caller's status flag */
    config_set_mqtt(&m);
    config_get_mqtt(&m);
    CHECK(m.connected);

    int after_mqtt = g_mock_nvs_writes;
    config_set_wifi_status(true, "10.0.0.14");
    wifi_config_state_t w;
    config_get_wifi(&w);
    CHECK(w.sta_connected);
    CHECK_STR(w.ip_addr, "10.0.0.14");
    config_set_wifi_status(false, NULL);
    config_get_wifi(&w);
    CHECK(!w.sta_connected);
    CHECK_STR(w.ip_addr, "0.0.0.0");
    config_set_wifi_status(false, "");
    config_get_wifi(&w);
    CHECK_STR(w.ip_addr, "0.0.0.0");
    CHECK_INT(g_mock_nvs_writes, after_mqtt);         /* link status never writes flash */
    CHECK(after_mqtt > writes);
    CHECK(config_get_revision() > rev);               /* but the page/state is refreshed */

    w.sta_connected = false;
    snprintf(w.ip_addr, sizeof(w.ip_addr), "1.2.3.4");
    snprintf(w.sta_ssid, sizeof(w.sta_ssid), "net");
    config_set_wifi_status(true, "10.0.0.14");
    config_set_wifi(&w);                              /* only SSID/password are taken */
    config_get_wifi(&w);
    CHECK(w.sta_connected);
    CHECK_STR(w.ip_addr, "10.0.0.14");
    CHECK_STR(w.sta_ssid, "net");
}

static void test_runtime_status_not_persisted(void) {
    factory_fresh();
    boot(boot_runtime_status);
}

static void boot_stats(void) {
    gateway_stats_t s;
    config_get_stats(&s);
    CHECK_INT(s.lora_rx_count, 0);
    config_inc_rx(); config_inc_rx();
    config_inc_tx();
    config_inc_crc_err();
    config_inc_tx_timeout();
    config_inc_init_fail();
    config_inc_mqtt_pub(); config_inc_mqtt_pub(); config_inc_mqtt_pub();
    config_inc_radio_reset();
    config_get_stats(&s);
    CHECK_INT(s.lora_rx_count, 2);
    CHECK_INT(s.lora_tx_count, 1);
    CHECK_INT(s.lora_crc_err_count, 1);
    CHECK_INT(s.lora_tx_timeout_count, 1);
    CHECK_INT(s.lora_init_fail_count, 1);
    CHECK_INT(s.mqtt_pub_count, 3);
    CHECK_INT(s.lora_radio_reset_count, 1);
    CHECK_INT(g_mock_nvs_writes, 0);
}

static void boot_stats_reset(void) {
    gateway_stats_t s;
    config_get_stats(&s);
    CHECK_INT(s.lora_rx_count, 0);                    /* counters are RAM only */
}

static void test_stats(void) {
    factory_fresh();
    boot(boot_stats);
    boot(boot_stats_reset);
}

/* ---- validators ---- */

static void test_validate_lora(void) {
    lora_config_t c = LORA_CONFIG_DEFAULT();
    CHECK(config_validate_lora(&c) == NULL);
#define LORA_BAD(field, val) do { lora_config_t b_ = c; b_.field = val; CHECK(config_validate_lora(&b_) != NULL); } while (0)
#define LORA_OK(field, val)  do { lora_config_t b_ = c; b_.field = val; CHECK(config_validate_lora(&b_) == NULL); } while (0)
    LORA_OK(frequency_hz, 137000000);  LORA_BAD(frequency_hz, 136999999);
    LORA_OK(frequency_hz, 1020000000); LORA_BAD(frequency_hz, 1020000001);
    LORA_BAD(frequency_hz, 0);
    LORA_OK(power_dbm, 2);   LORA_BAD(power_dbm, 1);
    LORA_OK(power_dbm, 20);  LORA_BAD(power_dbm, 21);  LORA_BAD(power_dbm, -5);
    LORA_OK(sf, LORA_SF7);   LORA_BAD(sf, LORA_SF6);
    LORA_OK(sf, LORA_SF12);  LORA_BAD(sf, (lora_sf_t)13);
    LORA_OK(bw, LORA_BW_7_8_KHZ); LORA_OK(bw, LORA_BW_500_KHZ);
    LORA_BAD(bw, (lora_bw_t)10);  LORA_BAD(bw, (lora_bw_t)-1);
    LORA_OK(cr, LORA_CR_4_5); LORA_OK(cr, LORA_CR_4_8);
    LORA_BAD(cr, (lora_cr_t)0); LORA_BAD(cr, (lora_cr_t)5);
    LORA_OK(preamble_length, 6); LORA_BAD(preamble_length, 5);
    LORA_OK(preamble_length, 65535);
    CHECK_STR(({ lora_config_t b_ = c; b_.sf = LORA_SF6; config_validate_lora(&b_); }), "sf must be 7-12");
}

static void test_validate_led(void) {
    led_config_t c = { .mode = LED_MODE_SOLID, .brightness = 31 };
    CHECK(config_validate_led(&c) == NULL);
    c.brightness = 32;
    CHECK(config_validate_led(&c) != NULL);
    c.brightness = 0;
    c.mode = LED_MODE_OFF;
    CHECK(config_validate_led(&c) == NULL);
    c.mode = LED_MODE_RAINBOW;
    CHECK(config_validate_led(&c) == NULL);
    c.mode = (led_mode_t)3;
    CHECK(config_validate_led(&c) != NULL);
}

static mqtt_config_t good_mqtt(void) {
    mqtt_config_t m = { .broker = "10.0.0.12", .port = 1883, .client_id = "c", .gateway_id = "gw-1",
                        .topic_prefix = "lora", .payload_format = PAYLOAD_FORMAT_HEX };
    return m;
}

static void test_validate_mqtt(void) {
    mqtt_config_t m = good_mqtt();
    CHECK(config_validate_mqtt(&m) == NULL);
#define MQTT_STR(field, val, ok) do { mqtt_config_t b_ = good_mqtt(); \
    snprintf(b_.field, sizeof(b_.field), "%s", val); \
    g_test_checks++; if ((config_validate_mqtt(&b_) == NULL) != (ok)) { g_test_failures++; \
    printf("  FAIL %s:%d %s=\"%s\" should be %s\n", __FILE__, __LINE__, #field, val, (ok) ? "accepted" : "rejected"); } } while (0)
    MQTT_STR(broker, "", false);
    MQTT_STR(client_id, "", false);
    MQTT_STR(gateway_id, "", false);
    MQTT_STR(gateway_id, "Gw_01-a", true);
    MQTT_STR(gateway_id, "gw/1", false);              /* would add a topic level */
    MQTT_STR(gateway_id, "gw+", false);
    MQTT_STR(gateway_id, "gw#", false);
    MQTT_STR(gateway_id, "gw 1", false);
    MQTT_STR(gateway_id, "gw.1", false);
    MQTT_STR(topic_prefix, "", false);
    MQTT_STR(topic_prefix, "home/lora", true);
    MQTT_STR(topic_prefix, "/lora", false);
    MQTT_STR(topic_prefix, "lora/", false);
    MQTT_STR(topic_prefix, "lo+ra", false);
    MQTT_STR(topic_prefix, "lora/#", false);
    m = good_mqtt(); m.port = 0;     CHECK(config_validate_mqtt(&m) != NULL);
    m = good_mqtt(); m.port = 65535; CHECK(config_validate_mqtt(&m) == NULL);
    m = good_mqtt(); m.payload_format = PAYLOAD_FORMAT_BASE64; CHECK(config_validate_mqtt(&m) == NULL);
    m = good_mqtt(); m.payload_format = (payload_format_t)2;   CHECK(config_validate_mqtt(&m) != NULL);
}

int main(void) {
    s_child_checks = mmap(NULL, sizeof(int), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    if (s_child_checks == MAP_FAILED) return 2;
    *s_child_checks = 0;
    snprintf(s_nvs_file, sizeof(s_nvs_file), "%s/gw_test_nvs_%d.bin",
             getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp", (int)getpid());
    RUN(test_first_boot_defaults);
    RUN(test_settings_survive_reboot);
    RUN(test_nvs_keys_valid);
    RUN(test_max_length_strings_survive_reboot);
    RUN(test_legacy_ids_migrated);
    RUN(test_invalid_blobs_ignored);
    RUN(test_wrong_size_blobs_ignored);
    RUN(test_invalid_port_and_format_ignored);
    RUN(test_factory_reset);
    RUN(test_revision_counters);
    RUN(test_runtime_status_not_persisted);
    RUN(test_stats);
    RUN(test_validate_lora);
    RUN(test_validate_led);
    RUN(test_validate_mqtt);
    unlink(s_nvs_file);
    g_test_checks += *s_child_checks;
    return TEST_SUMMARY("configuration");
}
