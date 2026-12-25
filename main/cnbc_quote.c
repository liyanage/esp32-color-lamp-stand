#include "cnbc_quote.h"

#include <errno.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"

static const char *string_field(const cJSON *object, const char *key)
{
    return cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(object, key));
}

static bool read_number(const cJSON *object, const char *key, double *value)
{
    const cJSON *field = cJSON_GetObjectItemCaseSensitive(object, key);
    if (cJSON_IsNumber(field)) {
        *value = field->valuedouble;
    } else if (cJSON_IsString(field)) {
        char *end;
        errno = 0;
        *value = strtod(field->valuestring, &end);
        if (errno || end == field->valuestring || *end != '\0') {
            return false;
        }
    } else {
        return false;
    }
    return isfinite(*value);
}

static bool select_session(const cJSON *regular, cnbc_quote_t *quote)
{
    const char *symbol = string_field(regular, "symbol");
    const char *status = string_field(regular, "curmktstatus");
    const cJSON *code = cJSON_GetObjectItemCaseSensitive(regular, "code");
    if (!symbol || strcmp(symbol, STOCK_SYMBOL) != 0 || !status ||
        !cJSON_IsNumber(code) || code->valuedouble != 0) {
        return false;
    }

    // A previous extended quote can remain in the response during regular trading.
    const cJSON *extended = cJSON_GetObjectItemCaseSensitive(regular, "ExtendedMktQuote");
    const char *type = string_field(extended, "type");
    if (type && (strcmp(status, type) == 0 || strcmp(status, "CLOSED") == 0)) {
        if (strcmp(type, "PRE_MKT") == 0 && read_number(extended, "change", &quote->change)) {
            quote->session = "pre-market";
            return true;
        }
        // The reported after-hours change starts at today's close, not the previous day's.
        double last, previous_close;
        if (strcmp(type, "POST_MKT") == 0 &&
            read_number(extended, "last", &last) && last > 0 &&
            read_number(regular, "previous_day_closing", &previous_close) && previous_close > 0) {
            quote->session = "after-hours";
            quote->change = last - previous_close;
            return true;
        }
    }

    quote->session = "regular";
    return read_number(regular, "change", &quote->change);
}

bool cnbc_parse_quote(const char *json, cnbc_quote_t *quote)
{
    cJSON *root = cJSON_ParseWithOpts(json, NULL, true);
    const cJSON *result = cJSON_GetObjectItemCaseSensitive(root, "FormattedQuoteResult");
    const cJSON *quotes = cJSON_GetObjectItemCaseSensitive(result, "FormattedQuote");
    bool valid = cJSON_IsArray(quotes) && select_session(cJSON_GetArrayItem(quotes, 0), quote);
    cJSON_Delete(root);
    return valid;
}
