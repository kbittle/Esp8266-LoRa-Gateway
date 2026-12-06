/* Controls and observations for the mocks, used by the tests. */
#ifndef MOCKS_H
#define MOCKS_H
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

/* mock_rtos.c */
extern uint32_t g_mock_ms;                       /* advanced by vTaskDelay */
extern void (*g_mock_delay_hook)(uint32_t ms);   /* called on every vTaskDelay */
extern int g_mock_mutex_depth;                   /* takes minus gives */
extern char g_mock_last_error[256];
extern int g_mock_error_count;
extern uint8_t g_mock_mac[6];

/* mock_nvs.c: in-memory NVS with the real key/namespace limits */
void mock_nvs_reset(void);
bool mock_nvs_save_file(const char *path);       /* persist across a simulated reboot */
bool mock_nvs_load_file(const char *path);
int  mock_nvs_entry_count(void);
const char *mock_nvs_entry_key(int i);
extern int g_mock_nvs_writes;                    /* successful set_* calls */
extern int g_mock_nvs_rejected_keys;             /* set_* calls refused for an invalid key */
extern int g_mock_nvs_open_handles;              /* open minus close */

/* mock_sx127x.c: register-level SX1276 model behind spi_trans()/gpio_set_level() */
void mock_sx_reset(void);                        /* power-on: registers to reset values */
uint8_t mock_sx_reg(uint8_t addr);
void mock_sx_set_reg(uint8_t addr, uint8_t v);   /* poke, e.g. to simulate a radio reset */
extern uint8_t g_mock_sx_version;                /* RegVersion, 0x12 for a real SX1276 */
extern bool g_mock_sx_drop_writes;               /* writes never land (wiring/SPI fault) */
extern bool g_mock_sx_tx_never_done;             /* TxDone never fires (brown-out) */
extern int  g_mock_sx_tx_ms;                     /* time from TX mode to TxDone */
extern uint8_t g_mock_sx_last_tx[256];           /* last packet sent over the air */
extern int  g_mock_sx_last_tx_len;
extern int  g_mock_sx_tx_count;
extern int  g_mock_sx_oversize_transfers;        /* spi_trans phases > 64 bytes (SDK rejects them) */
extern int  g_mock_sx_transfers_without_nss;     /* spi_trans while chip select is high */
extern int  g_mock_sx_hw_resets;
/* Deliver a packet as if received: needs the radio in RX continuous. */
bool mock_sx_receive(const uint8_t *data, uint8_t len, int8_t snr_raw, uint8_t rssi_raw,
                     bool crc_error, bool crc_present);
#endif
