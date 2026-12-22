#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "cnbc_quote.h"

static void check_quote(const char *status, const char *regular, const char *extended,
                        const char *session, double change)
{
    char json[512];
    int length = snprintf(json, sizeof(json),
        "{\"FormattedQuoteResult\":{\"FormattedQuote\":[{"
        "\"symbol\":\"" STOCK_SYMBOL "\",\"code\":0,\"curmktstatus\":\"%s\","
        "\"ExtendedMktQuote\":%s,\"change\":%s}]}}", status, extended, regular);
    assert(length > 0 && (size_t)length < sizeof(json));
    cnbc_quote_t quote;
    bool valid = cnbc_parse_quote(json, &quote);
    assert(valid == (session != NULL));
    if (valid) {
        assert(strcmp(quote.session, session) == 0);
        assert(quote.change == change);
    }
}

int main(void)
{
    const char *pre = "{\"type\":\"PRE_MKT\",\"change\":\"-1.25\"}";
    const char *post = "{\"type\":\"POST_MKT\",\"change\":\"+0.02\"}";
    check_quote("REG_MKT", "\"-0.47\"", post, "regular", -0.47);
    check_quote("PRE_MKT", "0.47", pre, "pre-market", -1.25);
    check_quote("POST_MKT", "\"-0.47\"", post, "after-hours", 0.02);
    check_quote("CLOSED", "-0.47", post, "after-hours", 0.02);
    check_quote("PRE_MKT", "-0.47", post, "regular", -0.47);
    check_quote("POST_MKT", "\"-0.47\"", "null", "regular", -0.47);
    check_quote("POST_MKT", "0.47", "{\"type\":\"POST_MKT\",\"change\":\"N/A\"}",
                "regular", 0.47);
    check_quote("POST_MKT", "-1", "{\"type\":\"POST_MKT\",\"change\":\"0.00\"}",
                "after-hours", 0);
    check_quote("REG_MKT", "\"-1%\"", post, NULL, 0);
    check_quote("REG_MKT", "\"NaN\"", "null", NULL, 0);

    cnbc_quote_t quote;
    assert(!cnbc_parse_quote("{\"FormattedQuoteResult\":", &quote));
    assert(!cnbc_parse_quote("{\"FormattedQuoteResult\":{\"FormattedQuote\":[]}}", &quote));
    puts("CNBC quote tests passed");
}
