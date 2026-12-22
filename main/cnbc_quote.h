#pragma once

#include <stdbool.h>

#define STOCK_SYMBOL "AAPL"

typedef struct {
    const char *session;
    double change;
} cnbc_quote_t;

bool cnbc_parse_quote(const char *json, cnbc_quote_t *quote);
