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

static bool read_change(const cJSON *object, double *change)
{
    const cJSON *field = cJSON_GetObjectItemCaseSensitive(object, "change");
    if (cJSON_IsNumber(field)) {
        *change = field->valuedouble;
    } else if (cJSON_IsString(field)) {
        char *end;
        errno = 0;
        *change = strtod(field->valuestring, &end);
        if (errno || end == field->valuestring || *end != '\0') {
            return false;
        }
    } else {
        return false;
    }
    return isfinite(*change);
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
    bool pre = type && strcmp(type, "PRE_MKT") == 0;
    bool post = type && strcmp(type, "POST_MKT") == 0;
    if ((pre || post) && (strcmp(status, type) == 0 || strcmp(status, "CLOSED") == 0) &&
        read_change(extended, &quote->change)) {
        quote->session = pre ? "pre-market" : "after-hours";
        return true;
    }

    quote->session = "regular";
    return read_change(regular, &quote->change);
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
