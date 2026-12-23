#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "quote_schedule.h"

#include <string.h>
#include <strings.h>
#include <time.h>

#define SECOND_US 1000000LL
#define INTERVAL_US (QUOTE_INTERVAL_SECONDS * SECOND_US)

static const char *skip_whitespace(const char *value)
{
    return value + strspn(value, " \t");
}

static int64_t http_date_us(const char *value)
{
    struct tm utc = {0};
    const char *end = strptime(value, "%a, %d %b %Y %H:%M:%S GMT", &utc);
    if (!end || end - value != 29 || *skip_whitespace(end) || utc.tm_sec > 59) {
        return 0;
    }
    time_t seconds = timegm(&utc);
    return seconds > 0 ? (int64_t)seconds * SECOND_US : 0;
}

void quote_time_header(quote_response_time_t *response, const char *name, const char *value,
                       int64_t now_us)
{
    if (!name || !value) {
        return;
    }
    value = skip_whitespace(value);
    if (strcasecmp(name, "Date") == 0) {
        int64_t utc_us = http_date_us(value);
        if (utc_us) {
            response->utc_offset_us = utc_us - now_us;
        }
    } else if (strcasecmp(name, "Retry-After") == 0) {
        // An absolute Retry-After can precede Date in the same response.
        if (*value < '0' || *value > '9') {
            response->retry_at_utc_us = http_date_us(value);
            return;
        }
        uint32_t seconds = 0;
        while (*value >= '0' && *value <= '9') {
            unsigned digit = *value - '0';
            if (seconds > (UINT32_MAX - digit) / 10) {
                return;
            }
            seconds = seconds * 10 + digit;
            ++value;
        }
        if (!*skip_whitespace(value)) {
            response->retry_after_seconds = seconds;
        }
    }
}

static int64_t retry_after_deadline(const quote_response_time_t *response, int64_t utc_offset_us,
                                    int64_t now_us)
{
    if (response->status != 429 && response->status != 503) {
        return 0;
    }
    if (response->retry_after_seconds) {
        return now_us + response->retry_after_seconds * SECOND_US;
    }
    if (utc_offset_us && response->retry_at_utc_us > now_us + utc_offset_us) {
        return response->retry_at_utc_us - utc_offset_us;
    }
    return 0;
}

static void schedule_request(quote_schedule_t *schedule, int64_t target_us)
{
    schedule->next_us = target_us < schedule->not_before_us ? schedule->not_before_us : target_us;
}

void quote_schedule_result(quote_schedule_t *schedule, const quote_response_time_t *response,
                           bool valid, int64_t now_us)
{
    static const unsigned retry_seconds[] = {10, 30, 60, 120, 300};
    if (response->utc_offset_us) {
        schedule->utc_offset_us = response->utc_offset_us;
    }

    // Keep the last time reference across connection failures and Wi-Fi outages.
    int64_t next_us = now_us + INTERVAL_US;
    if (schedule->utc_offset_us) {
        next_us -= (now_us + schedule->utc_offset_us) % INTERVAL_US;
    }
    schedule->not_before_us = 0;
    if (valid) {
        schedule->retry_step = 0;
        schedule->expires_us = now_us + QUOTE_MAX_AGE_SECONDS * SECOND_US;
    } else {
        int64_t retry_us = now_us + retry_seconds[schedule->retry_step] * SECOND_US;
        if (schedule->retry_step + 1 < sizeof(retry_seconds) / sizeof(retry_seconds[0])) {
            ++schedule->retry_step;
        }
        if (retry_us < next_us) {
            next_us = retry_us;
        }
        schedule->not_before_us = retry_after_deadline(response, schedule->utc_offset_us, now_us);
    }
    schedule_request(schedule, next_us);
}

void quote_schedule_reconnect(quote_schedule_t *schedule, int64_t now_us)
{
    schedule_request(schedule, now_us);
}

bool quote_schedule_expire(quote_schedule_t *schedule, int64_t now_us)
{
    if (!schedule->expires_us || now_us < schedule->expires_us) {
        return false;
    }
    schedule->expires_us = 0;
    return true;
}

int64_t quote_schedule_wakeup(const quote_schedule_t *schedule, bool online)
{
    int64_t next_us = online ? schedule->next_us : INT64_MAX;
    return schedule->expires_us && schedule->expires_us < next_us ? schedule->expires_us : next_us;
}
