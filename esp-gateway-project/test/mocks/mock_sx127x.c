/*
 * Register-level model of an SX1276 in LoRa mode, wired the way lora.c drives it:
 * chip select on GPIO5 (gpio_set_level), reset on GPIO4, transfers through spi_trans().
 *
 * Within one chip-select-low period the first MOSI byte is the address (bit 7 = write);
 * following bytes write or read consecutive registers, except RegFifo (0x00), which
 * reads/writes the FIFO at RegFifoAddrPtr and auto-increments that pointer instead.
 * Like the SDK, a single MOSI or MISO phase longer than 64 bytes is rejected.
 */
#include <string.h>
#include "driver/gpio.h"
#include "driver/spi.h"
#include "esp8266/spi_struct.h"
#include "mocks.h"

#define NSS_PIN 5
#define RST_PIN 4

#define R_FIFO          0x00
#define R_OP_MODE       0x01
#define R_FIFO_ADDR_PTR 0x0D
#define R_FIFO_TX_BASE  0x0E
#define R_FIFO_RX_BASE  0x0F
#define R_RX_CUR_ADDR   0x10
#define R_IRQ_FLAGS     0x12
#define R_RX_NB_BYTES   0x13
#define R_PKT_SNR       0x19
#define R_PKT_RSSI      0x1A
#define R_HOP_CHANNEL   0x1C
#define R_PAYLOAD_LEN   0x22
#define R_VERSION       0x42

#define MODE_MASK  0x07
#define M_SLEEP    0x00
#define M_STDBY    0x01
#define M_TX       0x03
#define M_RXCONT   0x05
#define LORA_BIT   0x80

spi_dev_t SPI1;

uint8_t g_mock_sx_version = 0x12;
bool g_mock_sx_drop_writes = false;
bool g_mock_sx_tx_never_done = false;
int  g_mock_sx_tx_ms = 30;
uint8_t g_mock_sx_last_tx[256];
int  g_mock_sx_last_tx_len = 0;
int  g_mock_sx_tx_count = 0;
int  g_mock_sx_oversize_transfers = 0;
int  g_mock_sx_transfers_without_nss = 0;
int  g_mock_sx_hw_resets = 0;

static uint8_t s_reg[0x80];
static uint8_t s_fifo[256];
static int s_nss = 1;
static int s_rst = 1;
static bool s_have_addr;
static uint8_t s_addr;
static bool s_write;
static int s_tx_elapsed = -1;   /* ms since entering TX, -1 when not transmitting */

static void delay_hook(uint32_t ms);

void mock_sx_reset(void) {
    memset(s_reg, 0, sizeof(s_reg));
    memset(s_fifo, 0, sizeof(s_fifo));
    s_reg[R_OP_MODE] = 0x09;      /* FSK/OOK standby: the reset default */
    s_reg[R_FIFO_TX_BASE] = 0x80;
    s_reg[R_PAYLOAD_LEN] = 0x01;
    s_tx_elapsed = -1;
    g_mock_delay_hook = delay_hook;
}

uint8_t mock_sx_reg(uint8_t addr) { return s_reg[addr & 0x7F]; }
void mock_sx_set_reg(uint8_t addr, uint8_t v) { s_reg[addr & 0x7F] = v; }

static void start_tx(void) {
    uint8_t len = s_reg[R_PAYLOAD_LEN];
    uint8_t base = s_reg[R_FIFO_TX_BASE];
    for (int i = 0; i < len; i++) g_mock_sx_last_tx[i] = s_fifo[(uint8_t)(base + i)];
    g_mock_sx_last_tx_len = len;
    s_tx_elapsed = 0;
}

static void delay_hook(uint32_t ms) {
    if (s_tx_elapsed < 0) return;
    s_tx_elapsed += (int)ms;
    if (!g_mock_sx_tx_never_done && s_tx_elapsed >= g_mock_sx_tx_ms) {
        s_tx_elapsed = -1;
        s_reg[R_IRQ_FLAGS] |= 0x08;                                        /* TxDone */
        s_reg[R_OP_MODE] = (s_reg[R_OP_MODE] & ~MODE_MASK) | M_STDBY;     /* back to standby */
        g_mock_sx_tx_count++;
    }
}

static void write_reg(uint8_t addr, uint8_t v) {
    if (g_mock_sx_drop_writes) return;
    switch (addr) {
    case R_FIFO:
        s_fifo[s_reg[R_FIFO_ADDR_PTR]++] = v;
        return;
    case R_OP_MODE: {
        /* LongRangeMode can only change while in sleep. */
        uint8_t lora = ((s_reg[R_OP_MODE] & MODE_MASK) == M_SLEEP) ? (v & LORA_BIT) : (s_reg[R_OP_MODE] & LORA_BIT);
        s_reg[R_OP_MODE] = lora | (v & 0x7F);
        if ((v & MODE_MASK) == M_TX && lora) start_tx();
        else s_tx_elapsed = -1;
        return;
    }
    case R_IRQ_FLAGS:
        s_reg[R_IRQ_FLAGS] &= (uint8_t)~v;   /* write 1 to clear */
        return;
    case R_VERSION: case R_RX_NB_BYTES: case R_RX_CUR_ADDR: case R_PKT_SNR: case R_PKT_RSSI:
        return;                               /* read-only */
    default:
        s_reg[addr] = v;
    }
}

static uint8_t read_reg(uint8_t addr) {
    if (addr == R_FIFO) return s_fifo[s_reg[R_FIFO_ADDR_PTR]++];
    if (addr == R_VERSION) return g_mock_sx_version;
    return s_reg[addr];
}

esp_err_t gpio_config(const gpio_config_t *cfg) { (void)cfg; return ESP_OK; }

esp_err_t gpio_set_level(gpio_num_t pin, uint32_t level) {
    if (pin == NSS_PIN) {
        if (s_nss && !level) s_have_addr = false;   /* falling edge starts a new access */
        s_nss = level ? 1 : 0;
    } else if (pin == RST_PIN) {
        if (!s_rst && level) {                       /* reset released */
            g_mock_sx_hw_resets++;
            mock_sx_reset();
        }
        s_rst = level ? 1 : 0;
    }
    return ESP_OK;
}

esp_err_t spi_init(spi_host_t host, spi_config_t *cfg) { (void)host; (void)cfg; return ESP_OK; }

esp_err_t spi_trans(spi_host_t host, spi_trans_t *t) {
    (void)host;
    if (t->bits.mosi > 512 || t->bits.miso > 512) {
        g_mock_sx_oversize_transfers++;
        return ESP_ERR_INVALID_ARG;
    }
    if (s_nss) {
        g_mock_sx_transfers_without_nss++;
        return ESP_OK;
    }
    const uint8_t *mosi = (const uint8_t *)t->mosi;
    for (uint32_t i = 0; mosi && i < t->bits.mosi / 8; i++) {
        if (!s_have_addr) {
            s_have_addr = true;
            s_addr = mosi[i] & 0x7F;
            s_write = (mosi[i] & 0x80) != 0;
        } else if (s_write) {
            write_reg(s_addr, mosi[i]);
            if (s_addr != R_FIFO) s_addr = (s_addr + 1) & 0x7F;
        }
    }
    uint8_t *miso = (uint8_t *)t->miso;
    for (uint32_t i = 0; miso && i < t->bits.miso / 8; i++) {
        miso[i] = read_reg(s_addr);
        if (s_addr != R_FIFO) s_addr = (s_addr + 1) & 0x7F;
    }
    return ESP_OK;
}

bool mock_sx_receive(const uint8_t *data, uint8_t len, int8_t snr_raw, uint8_t rssi_raw,
                     bool crc_error, bool crc_present) {
    if (s_reg[R_OP_MODE] != (LORA_BIT | M_RXCONT)) return false;
    uint8_t base = s_reg[R_FIFO_RX_BASE];
    for (int i = 0; i < len; i++) s_fifo[(uint8_t)(base + i)] = data[i];
    s_reg[R_RX_CUR_ADDR] = base;
    s_reg[R_RX_NB_BYTES] = len;
    s_reg[R_PKT_SNR] = (uint8_t)snr_raw;
    s_reg[R_PKT_RSSI] = rssi_raw;
    s_reg[R_HOP_CHANNEL] = crc_present ? 0x40 : 0x00;
    s_reg[R_IRQ_FLAGS] |= 0x40 | (crc_error ? 0x20 : 0);   /* RxDone [+ PayloadCrcError] */
    return true;
}
