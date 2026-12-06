#ifndef TIMEUTIL_H
#define TIMEUTIL_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Start SNTP (UTC) once the station has an IP. Safe to call repeatedly.
 * router_ip (may be NULL) is tried first: many routers answer NTP, and some networks
 * block outbound NTP to the internet.
 */
void time_sync_start(const char *router_ip);

/** True once the wall clock has been set by SNTP. */
bool time_is_synced(void);

/**
 * Current UTC time as ISO-8601 with milliseconds ("2026-12-05T20:01:02.123Z").
 * Returns false (and writes "") if the clock is not synced yet. buf needs >= 25 bytes.
 * A string is used because newlib-nano printf cannot format 64-bit integers.
 */
bool time_iso8601(char *buf, size_t len);

#ifdef __cplusplus
}
#endif

#endif // TIMEUTIL_H
