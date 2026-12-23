#pragma once

#include <stdbool.h>
#include <stdint.h>

#define QUOTE_INTERVAL_SECONDS (15 * 60)
#define QUOTE_MAX_AGE_SECONDS (30 * 60)

typedef struct {
    int64_t utc_offset_us;
    int64_t retry_at_utc_us;
    uint32_t retry_after_seconds;
    int status;
} quote_response_time_t;

typedef struct {
    int64_t utc_offset_us;
    int64_t next_us;
    int64_t not_before_us;
    int64_t expires_us;
    unsigned retry_step;
} quote_schedule_t;

void quote_time_header(quote_response_time_t *response, const char *name, const char *value,
                       int64_t now_us);
void quote_schedule_result(quote_schedule_t *schedule, const quote_response_time_t *response,
                           bool valid, int64_t now_us);
void quote_schedule_reconnect(quote_schedule_t *schedule, int64_t now_us);
bool quote_schedule_expire(quote_schedule_t *schedule, int64_t now_us);
int64_t quote_schedule_wakeup(const quote_schedule_t *schedule, bool online);
