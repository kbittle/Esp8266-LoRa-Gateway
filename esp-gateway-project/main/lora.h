#ifndef LORA_H
#define LORA_H

#include <stdint.h>
#include <stdbool.h>
#include "driver/spi.h"
#include "lora_defs.h"

#ifdef __cplusplus
extern "C" {
#endif

// Function Declarations

/** Hardware bring-up (GPIO, reset, SPI, chip ID check) followed by lora_configure(). */
bool lora_init(const lora_config_t *config);

/** (Re)apply modem settings to an already initialized radio. Leaves it in standby. */
bool lora_configure(const lora_config_t *config);

bool lora_check_connection(void);

/**
 * Hardware-reset the radio and re-apply config. Use when the radio has lost its state,
 * e.g. after a supply brown-out reset it back to FSK standby.
 */
bool lora_recover(const lora_config_t *config);

/**
 * True if the radio is still in the LoRa mode the driver left it in (RX continuous while
 * receiving). *op_mode receives RegOpMode (may be NULL).
 */
bool lora_radio_ok(uint8_t *op_mode);
bool lora_send_packet(const uint8_t *data, uint8_t length, uint32_t timeout_ms);

/** Metadata for a received packet. */
typedef struct {
    int16_t rssi_dbm;
    int8_t  snr_db;
    bool    crc_present;  // sender's header announced a payload CRC (and it passed)
} lora_rx_info_t;

/**
 * Wait up to timeout_ms for a packet. The radio is left in RX continuous mode between
 * calls so packets arriving between polls are not lost. info is optional (may be NULL).
 */
bool lora_receive_packet(uint8_t *buffer, uint8_t max_length, uint8_t *rx_length,
                         lora_rx_info_t *info, uint32_t timeout_ms);

/** Time on air in milliseconds for a payload of len bytes (Semtech AN1200.13 formula). */
uint32_t lora_airtime_ms(const lora_config_t *config, uint8_t len);

/** Bandwidth in Hz for a lora_bw_t code, 0 if invalid. */
uint32_t lora_bw_hz(lora_bw_t bw);

#ifdef __cplusplus
}
#endif

#endif // LORA_H
