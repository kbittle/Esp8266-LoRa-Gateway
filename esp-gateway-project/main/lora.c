#include "lora.h"
#include <string.h>
#include <math.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "logger.h"
#include "esp8266/pin_mux_register.h"
#include "esp8266/gpio_register.h"
#include "esp8266/spi_struct.h"
#include "configuration.h"

static const char *TAG = "lora_driver";

// -----------------------------------------------------------------------------
// SX1276/77/78 register map
// -----------------------------------------------------------------------------
#define REG_FIFO                 0x00
#define REG_OP_MODE               0x01
#define REG_FRF_MSB               0x06
#define REG_FRF_MID               0x07
#define REG_FRF_LSB               0x08
#define REG_PA_CONFIG              0x09
#define REG_OCP                   0x0B
#define REG_LNA                   0x0C
#define REG_FIFO_ADDR_PTR          0x0D
#define REG_FIFO_TX_BASE_ADDR      0x0E
#define REG_FIFO_RX_BASE_ADDR      0x0F
#define REG_FIFO_RX_CURRENT_ADDR   0x10
#define REG_IRQ_FLAGS_MASK         0x11
#define REG_IRQ_FLAGS              0x12
#define REG_RX_NB_BYTES            0x13
#define REG_HOP_CHANNEL            0x1C
#define REG_PKT_SNR_VALUE          0x19
#define REG_PKT_RSSI_VALUE         0x1A
#define REG_MODEM_CONFIG_1         0x1D
#define REG_MODEM_CONFIG_2         0x1E
#define REG_PREAMBLE_MSB           0x20
#define REG_PREAMBLE_LSB           0x21
#define REG_PAYLOAD_LENGTH         0x22
#define REG_MAX_PAYLOAD_LENGTH     0x23
#define REG_MODEM_CONFIG_3         0x26
#define REG_DETECTION_OPTIMIZE     0x31
#define REG_DETECTION_THRESHOLD    0x37
#define REG_SYNC_WORD              0x39
#define REG_DIO_MAPPING_1          0x40
#define REG_VERSION                0x42
#define REG_PA_DAC                 0x4D

// RegOpMode
#define LONG_RANGE_MODE       0x80
#define MODE_SLEEP             0x00
#define MODE_STDBY             0x01
#define MODE_TX                0x03
#define MODE_RX_CONTINUOUS     0x05

// RegPaConfig
#define PA_BOOST                0x80

// RegIrqFlags
#define IRQ_RX_TIMEOUT_MASK      0x80
#define IRQ_RX_DONE_MASK         0x40
#define IRQ_PAYLOAD_CRC_ERROR    0x20
#define IRQ_TX_DONE_MASK         0x08
#define IRQ_ALL_MASK             0xFF

#define SX1276_XTAL_FREQ  32000000.0
#define SX1276_FSTEP      (SX1276_XTAL_FREQ / 524288.0) // 2^19

// -----------------------------------------------------------------------------
// Low-level SPI register access
// -----------------------------------------------------------------------------

// The SDK's spi_trans() only waits for completion when there is a MISO phase: a
// write-only transfer returns while its bits are still being clocked out. Raising NSS
// then aborts the write, so every transfer goes through here and waits for the HSPI
// (SPI1) engine to go idle before the caller touches NSS.
static esp_err_t lora_spi_trans(spi_trans_t *trans) {
    esp_err_t err = spi_trans(HSPI_HOST, trans);
    while (SPI1.cmd.usr) {
    }
    return err;
}

static uint8_t lora_read_reg(uint8_t addr) {
    gpio_set_level(LORA_NSS_GPIO, 0);

    WORD_ALIGNED_ATTR uint32_t tx_word = 0;
    WORD_ALIGNED_ATTR uint32_t rx_word = 0;
    ((uint8_t *)&tx_word)[0] = addr & 0x7F;

    spi_trans_t trans = {0};
    trans.mosi = &tx_word;
    trans.miso = &rx_word;
    trans.bits.mosi = 8;
    trans.bits.miso = 8;
    lora_spi_trans(&trans);

    gpio_set_level(LORA_NSS_GPIO, 1);
    return ((uint8_t *)&rx_word)[0];
}

static void lora_write_reg(uint8_t addr, uint8_t value) {
    gpio_set_level(LORA_NSS_GPIO, 0);

    // Fixed shift order for ESP8266 little-endian memory layout
    WORD_ALIGNED_ATTR uint32_t tx_word = ((uint32_t)(addr | 0x80) << 0) | ((uint32_t)value << 8);

    spi_trans_t trans = {0};
    trans.mosi = &tx_word;
    trans.bits.mosi = 16;
    lora_spi_trans(&trans);

    gpio_set_level(LORA_NSS_GPIO, 1);
}

// The ESP8266 HSPI data buffer is 16 words, so the SDK rejects any single spi_trans()
// phase longer than 512 bits (64 bytes). FIFO bursts are therefore split into several
// transactions while NSS is held low; the SX127x auto-increments the FIFO pointer.
#define SPI_MAX_CHUNK_BYTES 64

static void lora_write_fifo(const uint8_t *data, uint8_t length) {
    static WORD_ALIGNED_ATTR uint32_t tx_words[SPI_MAX_CHUNK_BYTES / 4];
    uint8_t *tx = (uint8_t *)tx_words;

    gpio_set_level(LORA_NSS_GPIO, 0);

    // First chunk carries the register address byte.
    size_t chunk = (length > SPI_MAX_CHUNK_BYTES - 1) ? SPI_MAX_CHUNK_BYTES - 1 : length;
    tx[0] = REG_FIFO | 0x80;
    memcpy(&tx[1], data, chunk);

    spi_trans_t trans = {0};
    trans.mosi = tx_words;
    trans.bits.mosi = (chunk + 1) * 8;
    if (lora_spi_trans(&trans) != ESP_OK) {
        LOGE(TAG, "SPI FIFO write failed");
    }

    size_t done = chunk;
    while (done < length) {
        chunk = length - done;
        if (chunk > SPI_MAX_CHUNK_BYTES) chunk = SPI_MAX_CHUNK_BYTES;
        memcpy(tx, &data[done], chunk);

        spi_trans_t t = {0};
        t.mosi = tx_words;
        t.bits.mosi = chunk * 8;
        if (lora_spi_trans(&t) != ESP_OK) {
            LOGE(TAG, "SPI FIFO write failed");
        }
        done += chunk;
    }

    gpio_set_level(LORA_NSS_GPIO, 1);
}

static void lora_read_fifo(uint8_t *data, uint8_t length) {
    static WORD_ALIGNED_ATTR uint32_t tx_word = 0;
    static WORD_ALIGNED_ATTR uint32_t rx_words[SPI_MAX_CHUNK_BYTES / 4];
    ((uint8_t *)&tx_word)[0] = REG_FIFO & 0x7F;

    if (length == 0) return;

    gpio_set_level(LORA_NSS_GPIO, 0);

    size_t done = 0;
    bool first = true;
    while (done < length) {
        size_t chunk = length - done;
        if (chunk > SPI_MAX_CHUNK_BYTES) chunk = SPI_MAX_CHUNK_BYTES;

        spi_trans_t trans = {0};
        if (first) {
            // Address byte is only sent once; subsequent chunks just clock data out.
            trans.mosi = &tx_word;
            trans.bits.mosi = 8;
            first = false;
        }
        trans.miso = rx_words;
        trans.bits.miso = chunk * 8;
        if (lora_spi_trans(&trans) != ESP_OK) {
            LOGE(TAG, "SPI FIFO read failed");
        }

        memcpy(&data[done], rx_words, chunk);
        done += chunk;
    }

    gpio_set_level(LORA_NSS_GPIO, 1);
}

static void lora_set_mode(uint8_t mode) {
    lora_write_reg(REG_OP_MODE, LONG_RANGE_MODE | mode);
}


// True while the radio sits in RX continuous mode, so lora_receive_packet() does not
// need to restart the receiver (which would drop any packet already in flight).
static bool s_rx_active = false;

static const uint32_t s_bw_hz[] = {
    7800, 10400, 15600, 20800, 31250, 41700, 62500, 125000, 250000, 500000
};

// -----------------------------------------------------------------------------
// Driver Initialization & Configuration
// -----------------------------------------------------------------------------
bool lora_init(const lora_config_t *config) {
    if (config == NULL) {
        LOGE(TAG, "Configuration struct is NULL.");
        config_inc_init_fail();
        return false;
    }

    // 1. Configure Hardware GPIOs
    gpio_config_t io_conf = {
        .pin_bit_mask = (1ULL << LORA_NSS_GPIO) | (1ULL << LORA_RST_GPIO),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE
    };
    gpio_config(&io_conf);

    gpio_set_level(LORA_NSS_GPIO, 1);

    // 2. Hardware Reset Sequence
    gpio_set_level(LORA_RST_GPIO, 0);
    vTaskDelay(pdMS_TO_TICKS(10));
    gpio_set_level(LORA_RST_GPIO, 1);
    vTaskDelay(pdMS_TO_TICKS(10));

    // 3. Explicitly route GPIO12/13/14 to HSPI
    PIN_FUNC_SELECT(PERIPHS_IO_MUX_MTDI_U, 2);
    PIN_FUNC_SELECT(PERIPHS_IO_MUX_MTCK_U, 2);
    PIN_FUNC_SELECT(PERIPHS_IO_MUX_MTMS_U, 2);

    // 4. Initialize SPI Bus
    spi_config_t spi_conf = {
        .interface = { .cs_en = 0 },
        .clk_div = SPI_2MHz_DIV,
    };
    spi_init(HSPI_HOST, &spi_conf);

    // 5. Verify chip identity
    uint8_t version = lora_read_reg(REG_VERSION);
    if (version != 0x12) {
        LOGE(TAG, "Unexpected RegVersion 0x%02X (expected 0x12) - check wiring/chip.", version);
        config_inc_init_fail();
        return false;
    }

    // 6. Force SLEEP mode to lock into LoRa Mode (LongRangeMode can only change in sleep)
    lora_write_reg(REG_OP_MODE, MODE_SLEEP);
    vTaskDelay(pdMS_TO_TICKS(10));
    lora_set_mode(MODE_SLEEP);
    vTaskDelay(pdMS_TO_TICKS(10));

    return lora_configure(config);
}

bool lora_configure(const lora_config_t *config) {
    if (config == NULL) {
        return false;
    }

    s_rx_active = false;
    lora_set_mode(MODE_STDBY);

    // 7. Set RF Frequency
    uint64_t frf = (uint64_t)((double)config->frequency_hz / SX1276_FSTEP + 0.5);
    lora_write_reg(REG_FRF_MSB, (uint8_t)(frf >> 16));
    lora_write_reg(REG_FRF_MID, (uint8_t)(frf >> 8));
    lora_write_reg(REG_FRF_LSB, (uint8_t)(frf >> 0));

    // 8. Configure PA with bound protection
    int8_t power = config->power_dbm;
    if (power > 20) power = 20;
    if (power < 2)  power = 2; // Clamp minimum power to 2 dBm

    if (power > 17) {
        // +20 dBm mode draws up to ~120 mA: raise OCP to 140 mA (trim 17), otherwise
        // the default 100 mA limit clips output power.
        lora_write_reg(REG_PA_DAC, 0x87);
        lora_write_reg(REG_PA_CONFIG, PA_BOOST | (uint8_t)(power - 5));
        lora_write_reg(REG_OCP, 0x20 | 0x11);
    } else {
        lora_write_reg(REG_PA_DAC, 0x84);
        lora_write_reg(REG_PA_CONFIG, PA_BOOST | (uint8_t)(power - 2));
        lora_write_reg(REG_OCP, 0x20 | 0x0B); // 100 mA
    }

    // 9. LNA configuration
    lora_write_reg(REG_LNA, 0x23);

    // 10. FIFO base addresses
    lora_write_reg(REG_FIFO_TX_BASE_ADDR, 0x00);
    lora_write_reg(REG_FIFO_RX_BASE_ADDR, 0x00);

    // 11. Modem Config 1
    uint8_t mc1 = ((uint8_t)config->bw << 4) | ((uint8_t)config->cr << 1) |
                  (config->header_explicit ? 0 : 0x01);
    lora_write_reg(REG_MODEM_CONFIG_1, mc1);

    // 12. Modem Config 2
    uint8_t mc2 = ((uint8_t)config->sf << 4) | (config->crc_on ? 0x04 : 0x00);
    lora_write_reg(REG_MODEM_CONFIG_2, mc2);

    // 13. Modem Config 3: AGC auto on, LowDataRateOptimize is mandated whenever the
    //     symbol duration (2^SF / BW) exceeds 16 ms - not only for SF11/12 @ 125 kHz.
    uint32_t bw_hz = ((unsigned)config->bw < sizeof(s_bw_hz) / sizeof(s_bw_hz[0]))
                         ? s_bw_hz[config->bw] : 125000;
    bool ldro = ((uint32_t)(1UL << config->sf) * 1000UL) > (16UL * bw_hz);
    uint8_t mc3 = 0x04;
    if (ldro) mc3 |= 0x08;
    lora_write_reg(REG_MODEM_CONFIG_3, mc3);

    // 14. Detection optimize / threshold (values for SF7-SF12)
    lora_write_reg(REG_DETECTION_OPTIMIZE, 0xC3);
    lora_write_reg(REG_DETECTION_THRESHOLD, 0x0A);

    // 15. Preamble length
    lora_write_reg(REG_PREAMBLE_MSB, (uint8_t)(config->preamble_length >> 8));
    lora_write_reg(REG_PREAMBLE_LSB, (uint8_t)(config->preamble_length & 0xFF));

    // 16. Payload length
    lora_write_reg(REG_PAYLOAD_LENGTH, config->payload_length);
    lora_write_reg(REG_MAX_PAYLOAD_LENGTH, 0xFF);

    // 17. Sync word
    lora_write_reg(REG_SYNC_WORD, 0x34);

    // Read back a few registers: catches writes that did not land (SPI/wiring problems).
    uint8_t op = lora_read_reg(REG_OP_MODE);
    uint8_t rb_mc1 = lora_read_reg(REG_MODEM_CONFIG_1);
    uint8_t rb_mc2 = lora_read_reg(REG_MODEM_CONFIG_2) & 0xFC;   // low bits: SymbTimeout MSB
    uint8_t rb_sync = lora_read_reg(REG_SYNC_WORD);
    if (!(op & LONG_RANGE_MODE) || rb_mc1 != mc1 || rb_mc2 != (mc2 & 0xFC) || rb_sync != 0x34) {
        LOGE(TAG, "Config read-back mismatch: OpMode=0x%02X MC1=0x%02X/0x%02X MC2=0x%02X/0x%02X Sync=0x%02X",
             op, rb_mc1, mc1, rb_mc2, mc2 & 0xFC, rb_sync);
        config_inc_init_fail();
        return false;
    }

    LOGI(TAG, "Ra-01H configured: Freq=%lu Hz, Power=%d dBm, SF=%d, BW=%d, CR=%d, LDRO=%d",
             (unsigned long)config->frequency_hz, power, config->sf, config->bw, config->cr, ldro);

    return true;
}

bool lora_check_connection(void) {
    uint8_t version = lora_read_reg(REG_VERSION);
    if (version == 0x12) {
        LOGI(TAG, "Ra-01H status check OK! RegVersion: 0x%02X", version);
        return true;
    }
    LOGE(TAG, "Failed communication with Ra-01H module (RegVersion read: 0x%02X).", version);
    config_inc_init_fail();
    return false;
}

// -----------------------------------------------------------------------------
// Read / Write Packet API
// -----------------------------------------------------------------------------
bool lora_send_packet(const uint8_t *data, uint8_t length, uint32_t timeout_ms) {
    if (data == NULL || length == 0) return false;

    s_rx_active = false;
    lora_set_mode(MODE_STDBY);

    lora_write_reg(REG_FIFO_ADDR_PTR, 0x00);
    lora_write_fifo(data, length);
    lora_write_reg(REG_PAYLOAD_LENGTH, length);

    lora_write_reg(REG_IRQ_FLAGS, IRQ_ALL_MASK);
    lora_set_mode(MODE_TX);

    uint32_t elapsed = 0;
    while (elapsed < timeout_ms) {
        uint8_t irq = lora_read_reg(REG_IRQ_FLAGS);
        if (irq & IRQ_TX_DONE_MASK) {
            lora_write_reg(REG_IRQ_FLAGS, IRQ_ALL_MASK);
            LOGI(TAG, "Packet sent successfully (%d bytes).", length);
            lora_set_mode(MODE_STDBY);
            return true;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
        elapsed += 10;
    }

    // 0x09 here (FSK standby, the reset default) means the radio itself was reset,
    // typically by a supply brown-out when the PA switched on.
    LOGE(TAG, "TX timeout expired! RegOpMode=0x%02X RegIrqFlags=0x%02X",
         lora_read_reg(REG_OP_MODE), lora_read_reg(REG_IRQ_FLAGS));
    config_inc_tx_timeout();
    lora_write_reg(REG_IRQ_FLAGS, IRQ_ALL_MASK);
    lora_set_mode(MODE_STDBY);
    return false;
}

static void lora_hw_reset(void) {
    gpio_set_level(LORA_RST_GPIO, 0);
    vTaskDelay(pdMS_TO_TICKS(10));
    gpio_set_level(LORA_RST_GPIO, 1);
    vTaskDelay(pdMS_TO_TICKS(10));
}

bool lora_recover(const lora_config_t *config) {
    s_rx_active = false;
    lora_hw_reset();
    if (lora_read_reg(REG_VERSION) != 0x12) {
        LOGE(TAG, "Radio not responding after reset");
        return false;
    }
    lora_write_reg(REG_OP_MODE, MODE_SLEEP);
    vTaskDelay(pdMS_TO_TICKS(10));
    lora_set_mode(MODE_SLEEP);
    vTaskDelay(pdMS_TO_TICKS(10));
    return lora_configure(config);
}

bool lora_radio_ok(uint8_t *op_mode) {
    uint8_t op = lora_read_reg(REG_OP_MODE);
    if (op_mode) *op_mode = op;
    if (!(op & LONG_RANGE_MODE)) {
        return false;
    }
    if (s_rx_active && (op & 0x07) != MODE_RX_CONTINUOUS) {
        return false;
    }
    return true;
}

static void lora_start_rx(void) {
    lora_set_mode(MODE_STDBY);
    lora_write_reg(REG_FIFO_ADDR_PTR, 0x00);
    lora_write_reg(REG_IRQ_FLAGS, IRQ_ALL_MASK);
    lora_set_mode(MODE_RX_CONTINUOUS);
    s_rx_active = true;
}

uint32_t lora_bw_hz(lora_bw_t bw) {
    return ((unsigned)bw < sizeof(s_bw_hz) / sizeof(s_bw_hz[0])) ? s_bw_hz[bw] : 0;
}

uint32_t lora_airtime_ms(const lora_config_t *c, uint8_t len) {
    uint32_t bw = lora_bw_hz(c->bw);
    if (bw == 0) return 0;
    int sf = c->sf;
    // Symbol time in microseconds
    uint64_t tsym_us = ((uint64_t)1000000 << sf) / bw;
    bool de = ((uint32_t)(1UL << sf) * 1000UL) > (16UL * bw); // LDRO
    int ih = c->header_explicit ? 0 : 1;
    int crc = c->crc_on ? 1 : 0;

    int32_t num = 8 * (int32_t)len - 4 * sf + 28 + 16 * crc - 20 * ih;
    int32_t den = 4 * (sf - (de ? 2 : 0));
    int32_t n_payload = 8;
    if (num > 0) {
        n_payload += ((num + den - 1) / den) * ((int32_t)c->cr + 4);
    }
    // Preamble is (n_preamble + 4.25) symbols
    uint64_t t_us = (((uint64_t)c->preamble_length * 4 + 17) * tsym_us) / 4 +
                    (uint64_t)n_payload * tsym_us;
    return (uint32_t)((t_us + 999) / 1000);
}

bool lora_receive_packet(uint8_t *buffer, uint8_t max_length, uint8_t *rx_length,
                         lora_rx_info_t *info, uint32_t timeout_ms) {
    if (buffer == NULL || rx_length == NULL) return false;

    // Only (re)enter RX when not already receiving. Leaving the modem in RX continuous
    // between calls means a packet that straddles a poll timeout is still received.
    if (!s_rx_active) {
        lora_start_rx();
    }

    uint32_t elapsed = 0;
    while (elapsed <= timeout_ms) {
        uint8_t irq = lora_read_reg(REG_IRQ_FLAGS);

        if (irq & IRQ_RX_DONE_MASK) {
            if (irq & IRQ_PAYLOAD_CRC_ERROR) {
                config_inc_crc_err();
                lora_write_reg(REG_IRQ_FLAGS, IRQ_ALL_MASK);
                return false; // stay in RX continuous
            }

            uint8_t bytes_to_read = lora_read_reg(REG_RX_NB_BYTES);
            if (bytes_to_read > max_length) {
                bytes_to_read = max_length;
            }

            uint8_t fifo_addr = lora_read_reg(REG_FIFO_RX_CURRENT_ADDR);
            lora_write_reg(REG_FIFO_ADDR_PTR, fifo_addr);
            lora_read_fifo(buffer, bytes_to_read);
            *rx_length = bytes_to_read;

            // Packet SNR is in 0.25 dB steps (signed); packet RSSI uses the HF-port
            // offset (-157) since the Ra-01H is an 868/915 MHz module (datasheet 5.5.5).
            int8_t snr_raw = (int8_t)lora_read_reg(REG_PKT_SNR_VALUE);
            int16_t pkt_rssi = lora_read_reg(REG_PKT_RSSI_VALUE);
            int16_t rssi;
            if (snr_raw >= 0) {
                rssi = -157 + (int16_t)((16 * pkt_rssi) / 15);
            } else {
                rssi = -157 + pkt_rssi + (snr_raw / 4);
            }
            if (info) {
                info->rssi_dbm = rssi;
                info->snr_db = (int8_t)(snr_raw / 4);
                // RegHopChannel bit 6: CRC presence as announced in the received header
                info->crc_present = (lora_read_reg(REG_HOP_CHANNEL) & 0x40) != 0;
            }

            lora_write_reg(REG_IRQ_FLAGS, IRQ_ALL_MASK);
            LOGI(TAG, "Received packet (%d bytes, RSSI %d dBm, SNR %d dB).",
                 bytes_to_read, rssi, snr_raw / 4);
            return true; // stay in RX continuous
        }

        vTaskDelay(pdMS_TO_TICKS(10));
        elapsed += 10;
    }

    return false; // timeout: keep receiving, nothing in flight is lost
}
