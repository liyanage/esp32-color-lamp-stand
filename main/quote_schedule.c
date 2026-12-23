#define _XOPEN_SOURCE 700
#include "quote_schedule.h"

#include <string.h>
#include <time.h>

int seconds_to_next_quote(const char *http_date)
{
    if (!http_date || strlen(http_date) != 29) {
        return 0;
    }
    struct tm utc = {0};
    const char *end = strptime(http_date, "%a, %d %b %Y %H:%M:%S GMT", &utc);
    if (!end || *end || utc.tm_sec > 59) {
        return 0;
    }
    return QUOTE_INTERVAL_SECONDS - (utc.tm_min * 60 + utc.tm_sec) % QUOTE_INTERVAL_SECONDS;
}
