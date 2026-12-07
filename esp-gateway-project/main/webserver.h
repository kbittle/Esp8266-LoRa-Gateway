#ifndef WEBSERVER_H
#define WEBSERVER_H

#include "esp_err.h"
#include "esp_http_server.h"
#include "esp_wifi.h"
#include "configuration.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Create the log ring buffer lock. Call once at boot before starting tasks.
 */
void app_log_init(void);

/**
 * @brief Append a log entry to the in-RAM log ring buffer (thread-safe).
 */
void app_log_add(const char *msg);

/**
 * @brief Initializes Wi-Fi in AP + Station Mode (APSTA).
 */
void wifi_init_apsta(void);

/**
 * @brief Apply the saved station SSID/password: (re)connect, or disconnect if the SSID
 *        is empty. Used by the web UI and MQTT config/set.
 */
void wifi_apply_sta_config(void);

/**
 * @brief Starts the HTTP web server and registers handlers.
 */
httpd_handle_t start_webserver(void);

/**
 * @brief Lowest free stack (bytes) seen in the httpd task while serving the page, 0 if
 *        no page has been served yet.
 */
uint32_t webserver_stack_free(void);

/**
 * @brief Stops the HTTP web server.
 */
void stop_webserver(httpd_handle_t server);

#ifdef __cplusplus
}
#endif

#endif // WEBSERVER_H
