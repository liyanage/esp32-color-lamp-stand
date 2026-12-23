#pragma once

#define QUOTE_INTERVAL_SECONDS (15 * 60)

int seconds_to_next_quote(const char *http_date);
