#include "timeutil.h"
#include <sys/time.h>
#include <time.h>
#include <stdio.h>
#include "lwip/apps/sntp.h"
#include "logger.h"

static const char *TAG = "time";

// Anything before 2024-01-01 means the clock has not been set yet.
#define TIME_VALID_AFTER 1704067200LL

void time_sync_start(const char *router_ip) {
    // sntp_setservername() keeps the pointer, so the router address must persist.
    static char s_router[16];

    if (sntp_enabled()) {
        return;
    }
    snprintf(s_router, sizeof(s_router), "%s", router_ip ? router_ip : "");

    sntp_setoperatingmode(SNTP_OPMODE_POLL);
    int idx = 0;
    if (s_router[0] && idx < SNTP_MAX_SERVERS) sntp_setservername(idx++, s_router);
    if (idx < SNTP_MAX_SERVERS) sntp_setservername(idx++, "pool.ntp.org");
    if (idx < SNTP_MAX_SERVERS) sntp_setservername(idx++, "time.google.com");
    sntp_init();
    LOGI(TAG, "SNTP started (%d server(s), router %s)", idx, s_router[0] ? s_router : "-");
}

bool time_is_synced(void) {
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return tv.tv_sec > TIME_VALID_AFTER;
}

bool time_iso8601(char *buf, size_t len) {
    struct timeval tv;
    gettimeofday(&tv, NULL);
    if (tv.tv_sec <= TIME_VALID_AFTER || len < 25) {
        if (len > 0) buf[0] = '\0';
        return false;
    }
    time_t secs = tv.tv_sec;
    struct tm tm;
    gmtime_r(&secs, &tm);
    size_t n = strftime(buf, len, "%Y-%m-%dT%H:%M:%S", &tm);
    snprintf(buf + n, len - n, ".%03dZ", (int)(tv.tv_usec / 1000));
    return true;
}
