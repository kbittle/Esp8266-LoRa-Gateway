/*
 * lora.c (unchanged) against the register-level SX1276 model in mocks/mock_sx127x.c:
 * register values written by lora_configure(), FIFO transfers, TX/RX, recovery,
 * and lora_airtime_ms() against the datasheet formula.
 */
#include <math.h>
#include <stdlib.h>
#include "test.h"
#include "mocks.h"
#include "lora.h"
#include "configuration.h"

TEST_DEFINE_GLOBALS

static lora_config_t defaults(void) {
    lora_config_t c = LORA_CONFIG_DEFAULT();
    return c;
}

static gateway_stats_t stats(void) {
    gateway_stats_t s;
    config_get_stats(&s);
    return s;
}

static void fresh_radio(void) {
    mock_sx_reset();
    g_mock_sx_version = 0x12;
    g_mock_sx_drop_writes = false;
    g_mock_sx_tx_never_done = false;
    g_mock_sx_tx_ms = 30;
    g_mock_sx_oversize_transfers = 0;
    g_mock_sx_transfers_without_nss = 0;
}

static void init_default(void) {
    fresh_radio();
    lora_config_t c = defaults();
    CHECK(lora_init(&c));
}

/* ---- configuration registers ---- */

static void test_init_default_registers(void) {
    init_default();
    CHECK_INT(mock_sx_reg(0x01), 0x81);              /* LoRa mode, standby */
    CHECK_INT(mock_sx_reg(0x06), 0xE4);              /* 915 MHz = 0xE4C000 * 61.035 Hz */
    CHECK_INT(mock_sx_reg(0x07), 0xC0);
    CHECK_INT(mock_sx_reg(0x08), 0x00);
    CHECK_INT(mock_sx_reg(0x09), 0x80);              /* PA_BOOST, 2 dBm */
    CHECK_INT(mock_sx_reg(0x4D), 0x84);              /* PaDac normal */
    CHECK_INT(mock_sx_reg(0x0B), 0x2B);              /* OCP 100 mA */
    CHECK_INT(mock_sx_reg(0x0C), 0x23);              /* LNA max gain, boost */
    CHECK_INT(mock_sx_reg(0x0E), 0x00);              /* TX FIFO base */
    CHECK_INT(mock_sx_reg(0x0F), 0x00);              /* RX FIFO base */
    CHECK_INT(mock_sx_reg(0x1D), 0x72);              /* BW125, CR4/5, explicit header */
    CHECK_INT(mock_sx_reg(0x1E), 0x74);              /* SF7, CRC on */
    CHECK_INT(mock_sx_reg(0x26), 0x04);              /* AGC auto, no LDRO */
    CHECK_INT(mock_sx_reg(0x31), 0xC3);
    CHECK_INT(mock_sx_reg(0x37), 0x0A);
    CHECK_INT(mock_sx_reg(0x20), 0x00);              /* preamble 8 */
    CHECK_INT(mock_sx_reg(0x21), 0x08);
    CHECK_INT(mock_sx_reg(0x22), 255);
    CHECK_INT(mock_sx_reg(0x23), 0xFF);
    CHECK_INT(mock_sx_reg(0x39), 0x34);              /* private sync word */
    CHECK_INT(g_mock_sx_oversize_transfers, 0);
    CHECK_INT(g_mock_sx_transfers_without_nss, 0);
}

static void test_frequency_registers(void) {
    static const struct { uint32_t hz; uint32_t frf; } cases[] = {
        { 915000000, 0xE4C000 }, { 868000000, 0xD90000 }, { 433000000, 0x6C4000 },
        { 868100000, 0xD90666 }, { 923300000, 0xE6D333 }, { 137000000, 0x224000 },
        { 1020000000, 0xFF0000 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        fresh_radio();
        lora_config_t c = defaults();
        c.frequency_hz = cases[i].hz;
        CHECK(lora_init(&c));
        uint32_t frf = ((uint32_t)mock_sx_reg(0x06) << 16) | ((uint32_t)mock_sx_reg(0x07) << 8) | mock_sx_reg(0x08);
        CHECK_INT(frf, cases[i].frf);
    }
}

static void test_power_registers(void) {
    static const struct { int8_t dbm; uint8_t pa, dac, ocp; } cases[] = {
        { 2, 0x80, 0x84, 0x2B }, { 10, 0x88, 0x84, 0x2B }, { 17, 0x8F, 0x84, 0x2B },
        { 18, 0x8D, 0x87, 0x31 }, { 20, 0x8F, 0x87, 0x31 },
        { 25, 0x8F, 0x87, 0x31 },   /* clamped to 20 */
        { -3, 0x80, 0x84, 0x2B },   /* clamped to 2 */
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        fresh_radio();
        lora_config_t c = defaults();
        c.power_dbm = cases[i].dbm;
        CHECK(lora_init(&c));
        CHECK_INT(mock_sx_reg(0x09), cases[i].pa);
        CHECK_INT(mock_sx_reg(0x4D), cases[i].dac);
        CHECK_INT(mock_sx_reg(0x0B), cases[i].ocp);
    }
}

static void test_modem_registers(void) {
    static const struct { lora_sf_t sf; lora_bw_t bw; lora_cr_t cr; bool crc, expl; uint8_t mc1, mc2, mc3; } cases[] = {
        { LORA_SF7,  LORA_BW_125_KHZ,  LORA_CR_4_5, true,  true,  0x72, 0x74, 0x04 },
        { LORA_SF12, LORA_BW_125_KHZ,  LORA_CR_4_8, true,  true,  0x78, 0xC4, 0x0C },  /* LDRO */
        { LORA_SF11, LORA_BW_125_KHZ,  LORA_CR_4_5, false, true,  0x72, 0xB0, 0x0C },  /* LDRO */
        { LORA_SF10, LORA_BW_125_KHZ,  LORA_CR_4_6, true,  false, 0x75, 0xA4, 0x04 },  /* implicit hdr */
        { LORA_SF12, LORA_BW_250_KHZ,  LORA_CR_4_5, true,  true,  0x82, 0xC4, 0x0C },  /* 16.4 ms: LDRO */
        { LORA_SF11, LORA_BW_250_KHZ,  LORA_CR_4_5, true,  true,  0x82, 0xB4, 0x04 },  /*  8.2 ms */
        { LORA_SF10, LORA_BW_62_5_KHZ, LORA_CR_4_5, true,  true,  0x62, 0xA4, 0x0C },  /* 16.4 ms: LDRO */
        { LORA_SF7,  LORA_BW_500_KHZ,  LORA_CR_4_7, true,  true,  0x96, 0x74, 0x04 },
        { LORA_SF7,  LORA_BW_7_8_KHZ,  LORA_CR_4_5, true,  true,  0x02, 0x74, 0x0C },  /* 16.4 ms: LDRO */
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        fresh_radio();
        lora_config_t c = defaults();
        c.sf = cases[i].sf; c.bw = cases[i].bw; c.cr = cases[i].cr;
        c.crc_on = cases[i].crc; c.header_explicit = cases[i].expl;
        CHECK(lora_init(&c));
        CHECK_INT(mock_sx_reg(0x1D), cases[i].mc1);
        CHECK_INT(mock_sx_reg(0x1E), cases[i].mc2);
        CHECK_INT(mock_sx_reg(0x26), cases[i].mc3);
    }
}

static void test_preamble_registers(void) {
    fresh_radio();
    lora_config_t c = defaults();
    c.preamble_length = 0x1234;
    CHECK(lora_init(&c));
    CHECK_INT(mock_sx_reg(0x20), 0x12);
    CHECK_INT(mock_sx_reg(0x21), 0x34);
}

static void test_reconfigure_live(void) {
    init_default();
    lora_config_t c = defaults();
    c.sf = LORA_SF9;
    c.frequency_hz = 868000000;
    CHECK(lora_configure(&c));
    CHECK_INT(mock_sx_reg(0x1E), 0x94);
    CHECK_INT(mock_sx_reg(0x06), 0xD9);
    CHECK_INT(mock_sx_reg(0x01), 0x81);
}

/* ---- failure detection ---- */

static void test_init_wrong_chip(void) {
    fresh_radio();
    g_mock_sx_version = 0x00;     /* nothing on the bus */
    uint32_t before = stats().lora_init_fail_count;
    lora_config_t c = defaults();
    CHECK(!lora_init(&c));
    CHECK_INT(stats().lora_init_fail_count, before + 1);
    CHECK(!lora_check_connection());
    g_mock_sx_version = 0x12;
    CHECK(lora_check_connection());
}

static void test_init_null_config(void) {
    fresh_radio();
    CHECK(!lora_init(NULL));
    CHECK(!lora_configure(NULL));
}

static void test_configure_readback_mismatch(void) {
    init_default();
    g_mock_sx_drop_writes = true;     /* e.g. the write-only SPI transfer that never completed */
    uint32_t before = stats().lora_init_fail_count;
    lora_config_t c = defaults();
    c.sf = LORA_SF10;
    CHECK(!lora_configure(&c));
    CHECK_INT(stats().lora_init_fail_count, before + 1);
    CHECK(strstr(g_mock_last_error, "read-back mismatch") != NULL);
}

static void test_configure_not_in_lora_mode(void) {
    init_default();
    mock_sx_set_reg(0x01, 0x09);      /* radio reset itself: FSK standby, can't leave FSK outside sleep */
    lora_config_t c = defaults();
    CHECK(!lora_configure(&c));
}

/* ---- transmit ---- */

static void test_send_short_packet(void) {
    init_default();
    const uint8_t msg[] = "Hello World!";
    int sent_before = g_mock_sx_tx_count;
    CHECK(lora_send_packet(msg, 12, 1000));
    CHECK_INT(g_mock_sx_tx_count, sent_before + 1);
    CHECK_INT(g_mock_sx_last_tx_len, 12);
    CHECK_MEM(g_mock_sx_last_tx, msg, 12);
    CHECK_INT(mock_sx_reg(0x12), 0x00);           /* IRQ flags cleared */
    CHECK_INT(mock_sx_reg(0x01), 0x81);           /* standby afterwards */
}

static void test_send_chunked_lengths(void) {
    /* The SDK limits a transfer phase to 64 bytes, so the FIFO write is chunked:
     * exercise every boundary around the chunk size and the 255-byte maximum. */
    static const uint8_t lens[] = { 1, 62, 63, 64, 65, 126, 127, 128, 129, 200, 254, 255 };
    for (size_t i = 0; i < sizeof(lens); i++) {
        init_default();
        uint8_t data[255];
        for (int j = 0; j < lens[i]; j++) data[j] = (uint8_t)(j * 7 + lens[i]);
        CHECK(lora_send_packet(data, lens[i], 1000));
        CHECK_INT(g_mock_sx_last_tx_len, lens[i]);
        CHECK_MEM(g_mock_sx_last_tx, data, lens[i]);
    }
    CHECK_INT(g_mock_sx_oversize_transfers, 0);
    CHECK_INT(g_mock_sx_transfers_without_nss, 0);
}

static void test_send_rejects_empty(void) {
    init_default();
    const uint8_t b = 0;
    CHECK(!lora_send_packet(NULL, 5, 100));
    CHECK(!lora_send_packet(&b, 0, 100));
}

static void test_send_timeout(void) {
    init_default();
    g_mock_sx_tx_never_done = true;
    uint32_t before = stats().lora_tx_timeout_count;
    uint32_t t0 = g_mock_ms;
    const uint8_t msg[] = "x";
    CHECK(!lora_send_packet(msg, 1, 200));
    CHECK(g_mock_ms - t0 >= 200);
    CHECK(g_mock_ms - t0 < 300);
    CHECK_INT(stats().lora_tx_timeout_count, before + 1);
    CHECK_INT(mock_sx_reg(0x01), 0x81);           /* left in standby */
}

/* ---- receive ---- */

static void test_receive_packet(void) {
    init_default();
    uint8_t buf[256];
    uint8_t len = 0;
    lora_rx_info_t info;
    CHECK(!lora_receive_packet(buf, 255, &len, &info, 0));   /* nothing yet; enters RX */
    CHECK_INT(mock_sx_reg(0x01), 0x85);                      /* RX continuous */

    uint8_t pkt[100];
    for (int i = 0; i < 100; i++) pkt[i] = (uint8_t)(255 - i);
    CHECK(mock_sx_receive(pkt, 100, 20 /* +5 dB */, 100, false, true));
    CHECK(lora_receive_packet(buf, 255, &len, &info, 100));
    CHECK_INT(len, 100);
    CHECK_MEM(buf, pkt, 100);
    CHECK_INT(info.snr_db, 5);
    CHECK_INT(info.rssi_dbm, -157 + (16 * 100) / 15);        /* positive SNR: datasheet 5.5.5 */
    CHECK(info.crc_present);
    CHECK_INT(mock_sx_reg(0x12), 0x00);
    CHECK_INT(mock_sx_reg(0x01), 0x85);                      /* still receiving */
}

static void test_receive_negative_snr(void) {
    init_default();
    uint8_t buf[256], len = 0;
    lora_rx_info_t info;
    lora_receive_packet(buf, 255, &len, &info, 0);
    const uint8_t pkt[] = { 1, 2, 3 };
    CHECK(mock_sx_receive(pkt, 3, -30 /* -7.5 dB */, 60, false, false));
    CHECK(lora_receive_packet(buf, 255, &len, &info, 100));
    CHECK_INT(info.snr_db, -7);
    CHECK_INT(info.rssi_dbm, -157 + 60 + (-30 / 4));
    CHECK(!info.crc_present);
}

static void test_receive_crc_error(void) {
    init_default();
    uint8_t buf[256], len = 0;
    lora_receive_packet(buf, 255, &len, NULL, 0);
    uint32_t before = stats().lora_crc_err_count;
    const uint8_t pkt[] = { 9, 9 };
    CHECK(mock_sx_receive(pkt, 2, 0, 50, true, true));
    CHECK(!lora_receive_packet(buf, 255, &len, NULL, 100));
    CHECK_INT(stats().lora_crc_err_count, before + 1);
    CHECK_INT(mock_sx_reg(0x12), 0x00);
    CHECK_INT(mock_sx_reg(0x01), 0x85);
}

static void test_receive_truncates_to_buffer(void) {
    init_default();
    uint8_t buf[256], len = 0;
    lora_receive_packet(buf, 255, &len, NULL, 0);
    uint8_t pkt[200];
    for (int i = 0; i < 200; i++) pkt[i] = (uint8_t)i;
    memset(buf, 0xEE, sizeof(buf));
    CHECK(mock_sx_receive(pkt, 200, 0, 50, false, true));
    CHECK(lora_receive_packet(buf, 50, &len, NULL, 100));
    CHECK_INT(len, 50);
    CHECK_MEM(buf, pkt, 50);
    CHECK_INT(buf[50], 0xEE);                                /* nothing written past max_length */
}

static void test_receive_full_length(void) {
    init_default();
    uint8_t buf[256], len = 0;
    lora_receive_packet(buf, 255, &len, NULL, 0);
    uint8_t pkt[255];
    for (int i = 0; i < 255; i++) pkt[i] = (uint8_t)(i ^ 0x5A);
    CHECK(mock_sx_receive(pkt, 255, 0, 50, false, true));
    CHECK(lora_receive_packet(buf, 255, &len, NULL, 100));
    CHECK_INT(len, 255);
    CHECK_MEM(buf, pkt, 255);
    CHECK_INT(g_mock_sx_oversize_transfers, 0);
}

static void test_receive_null_args(void) {
    init_default();
    uint8_t buf[4], len;
    CHECK(!lora_receive_packet(NULL, 4, &len, NULL, 0));
    CHECK(!lora_receive_packet(buf, 4, NULL, NULL, 0));
}

static void test_tx_then_rx_resumes(void) {
    init_default();
    uint8_t buf[256], len = 0;
    lora_receive_packet(buf, 255, &len, NULL, 0);
    const uint8_t msg[] = "ping";
    CHECK(lora_send_packet(msg, 4, 1000));
    lora_receive_packet(buf, 255, &len, NULL, 0);            /* must re-enter RX after a TX */
    CHECK_INT(mock_sx_reg(0x01), 0x85);
}

/* ---- health check and recovery ---- */

static void test_radio_ok_and_recover(void) {
    init_default();
    uint8_t buf[256], len = 0, op = 0;
    lora_receive_packet(buf, 255, &len, NULL, 0);
    CHECK(lora_radio_ok(&op));
    CHECK_INT(op, 0x85);

    mock_sx_reset();                                          /* brown-out: radio back to FSK standby */
    CHECK(!lora_radio_ok(&op));
    CHECK_INT(op, 0x09);

    lora_config_t c = defaults();
    c.sf = LORA_SF9;
    int resets = g_mock_sx_hw_resets;
    CHECK(lora_recover(&c));
    CHECK_INT(g_mock_sx_hw_resets, resets + 1);
    CHECK_INT(mock_sx_reg(0x1E), 0x94);
    CHECK_INT(mock_sx_reg(0x39), 0x34);
    CHECK(lora_radio_ok(&op));
}

static void test_radio_ok_detects_rx_dropout(void) {
    init_default();
    uint8_t buf[256], len = 0, op = 0;
    lora_receive_packet(buf, 255, &len, NULL, 0);
    mock_sx_set_reg(0x01, 0x81);                              /* LoRa standby, but we were receiving */
    CHECK(!lora_radio_ok(&op));
    CHECK(lora_radio_ok(NULL) == false);
}

static void test_recover_dead_radio(void) {
    init_default();
    g_mock_sx_version = 0xFF;
    lora_config_t c = defaults();
    CHECK(!lora_recover(&c));
    g_mock_sx_version = 0x12;
}

/* ---- airtime ---- */

static const uint32_t BW_HZ[] = { 7800, 10400, 15600, 20800, 31250, 41700, 62500, 125000, 250000, 500000 };

/* SX1276 datasheet 4.1.1.7, in floating point. */
static double ref_airtime_ms(int sf, uint32_t bw, int cr, int pre, bool crc, bool explicit_hdr, int len) {
    double tsym = ldexp(1.0, sf) / bw * 1000.0;
    int de = tsym > 16.0 ? 1 : 0;
    int ih = explicit_hdr ? 0 : 1;
    double num = 8.0 * len - 4.0 * sf + 28 + 16 * (crc ? 1 : 0) - 20 * ih;
    double n = 8 + fmax(ceil(num / (4.0 * (sf - 2 * de))) * (cr + 4), 0);
    return (pre + 4.25) * tsym + n * tsym;
}

static void test_bw_table(void) {
    for (int i = 0; i <= 9; i++) CHECK_INT(lora_bw_hz((lora_bw_t)i), BW_HZ[i]);
    CHECK_INT(lora_bw_hz((lora_bw_t)10), 0);
    CHECK_INT(lora_bw_hz((lora_bw_t)-1), 0);
}

static void test_airtime_known_values(void) {
    /* Values checked against the on-air timing measured on the gateway and the
     * Semtech LoRa calculator (SF7/125 kHz/CR4/5, preamble 8, CRC, explicit header). */
    lora_config_t c = defaults();
    CHECK_INT(lora_airtime_ms(&c, 5), 31);
    CHECK_INT(lora_airtime_ms(&c, 12), 42);    /* 41.2 ms, rounded up */
    CHECK_INT(lora_airtime_ms(&c, 255), 400);
    c.sf = LORA_SF10;
    CHECK_INT(lora_airtime_ms(&c, 8), 248);
    c.sf = LORA_SF12;
    CHECK_INT(lora_airtime_ms(&c, 10), 992);   /* 991.2 ms with LDRO */
    c.bw = (lora_bw_t)12;
    CHECK_INT(lora_airtime_ms(&c, 10), 0);     /* invalid bandwidth */
}

static void test_airtime_matches_datasheet(void) {
    /* Every SF/BW/CR/CRC/header combination, payload 0-255: the integer implementation
     * must equal the datasheet formula rounded up to whole milliseconds (within 1 ms,
     * as the symbol time is truncated to whole microseconds). */
    int checked = 0, worst = 0;
    for (int sf = 7; sf <= 12; sf++)
    for (int bw = 0; bw <= 9; bw++)
    for (int cr = 1; cr <= 4; cr++)
    for (int flags = 0; flags < 4; flags++)
    for (int len = 0; len <= 255; len += 1) {
        lora_config_t c = defaults();
        c.sf = (lora_sf_t)sf; c.bw = (lora_bw_t)bw; c.cr = (lora_cr_t)cr;
        c.crc_on = flags & 1; c.header_explicit = (flags & 2) != 0;
        c.preamble_length = 8;
        double ref = ref_airtime_ms(sf, BW_HZ[bw], cr, 8, c.crc_on, c.header_explicit, len);
        long got = (long)lora_airtime_ms(&c, (uint8_t)len);
        long want = (long)ceil(ref - 1e-9);
        long diff = labs(got - want);
        if (diff > worst) worst = (int)diff;
        if (diff > 1) {
            CHECK_INT(got, want);
            return;
        }
        checked++;
    }
    CHECK(checked == 6 * 10 * 4 * 4 * 256);
    CHECK(worst <= 1);
}

static void test_airtime_preamble(void) {
    lora_config_t c = defaults();
    c.preamble_length = 6;
    uint32_t a6 = lora_airtime_ms(&c, 10);
    c.preamble_length = 16;
    uint32_t a16 = lora_airtime_ms(&c, 10);
    CHECK_INT(a16 - a6, 10);   /* 10 extra symbols of 1.024 ms */
}

int main(void) {
    config_init();
    RUN(test_init_default_registers);
    RUN(test_frequency_registers);
    RUN(test_power_registers);
    RUN(test_modem_registers);
    RUN(test_preamble_registers);
    RUN(test_reconfigure_live);
    RUN(test_init_wrong_chip);
    RUN(test_init_null_config);
    RUN(test_configure_readback_mismatch);
    RUN(test_configure_not_in_lora_mode);
    RUN(test_send_short_packet);
    RUN(test_send_chunked_lengths);
    RUN(test_send_rejects_empty);
    RUN(test_send_timeout);
    RUN(test_receive_packet);
    RUN(test_receive_negative_snr);
    RUN(test_receive_crc_error);
    RUN(test_receive_truncates_to_buffer);
    RUN(test_receive_full_length);
    RUN(test_receive_null_args);
    RUN(test_tx_then_rx_resumes);
    RUN(test_radio_ok_and_recover);
    RUN(test_radio_ok_detects_rx_dropout);
    RUN(test_recover_dead_radio);
    RUN(test_bw_table);
    RUN(test_airtime_known_values);
    RUN(test_airtime_matches_datasheet);
    RUN(test_airtime_preamble);
    CHECK_INT(g_mock_mutex_depth, 0);
    return TEST_SUMMARY("lora");
}
