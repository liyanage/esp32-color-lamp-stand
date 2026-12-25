#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "cnbc_quote.h"
#include "quote_schedule.h"

#define SEC 1000000LL

static void record_result(quote_schedule_t *schedule, int64_t now_us, bool valid,
                          int status, const char *date, const char *retry_after)
{
    quote_response_time_t response = {.status = status};
    quote_time_header(&response, "retry-after", retry_after, now_us);
    quote_time_header(&response, "DATE", date, now_us);
    quote_schedule_result(schedule, &response, valid, now_us);
}

static void check_schedule(void)
{
    char date[40];
    for (int second = 0; second < 3600; ++second) {
        snprintf(date, sizeof(date), "Wed, 23 Dec 2026 23:%02d:%02d GMT", second / 60, second % 60);
        quote_schedule_t schedule = {0};
        record_result(&schedule, 123456, true, 200, date, NULL);
        assert(schedule.next_us == 123456 + (900 - second % 900) * SEC);
    }
    const char *invalid[] = {NULL, "", "Wed, 23 Dec 2026 19:45:00 PST",
                             "Wed, 23 Dec 2026 19:60:00 GMT", "Wed, 23 Dec 2026 19:44:60 GMT"};
    for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i) {
        quote_schedule_t schedule = {0};
        record_result(&schedule, 0, true, 200, invalid[i], NULL);
        assert(schedule.utc_offset_us == 0 && schedule.next_us == 900 * SEC);
    }
}

static void check_retries(void)
{
    quote_schedule_t schedule = {0};
    const int delays[] = {10, 30, 60, 120, 300, 300, 300};
    assert(quote_schedule_wakeup(&schedule, false) == INT64_MAX);
    for (size_t i = 0; i < sizeof(delays) / sizeof(delays[0]); ++i) {
        int64_t now = schedule.next_us;
        record_result(&schedule, now, false, 0, NULL, NULL);
        assert(schedule.next_us == now + delays[i] * SEC);
        assert(!schedule.expires_us);
    }
    quote_schedule_reconnect(&schedule, 850 * SEC);
    assert(schedule.next_us == 850 * SEC);
    record_result(&schedule, 850 * SEC, true, 200, "Wed, 23 Dec 2026 20:29:48 GMT", NULL);
    assert(schedule.next_us == 862 * SEC);
    record_result(&schedule, 851 * SEC, false, 200, NULL, NULL);
    assert(schedule.next_us == 861 * SEC);
    record_result(&schedule, 861 * SEC, false, 0, NULL, NULL);
    assert(schedule.next_us == 862 * SEC);
    record_result(&schedule, 863 * SEC, true, 200, NULL, NULL);
    assert(schedule.next_us == 1762 * SEC);
    assert(schedule.expires_us == 2663 * SEC);
}

static void check_rate_limits_and_expiry(void)
{
    quote_schedule_t schedule = {0};
    record_result(&schedule, 0, true, 200, "Wed, 23 Dec 2026 23:59:50 GMT", NULL);
    record_result(&schedule, SEC, false, 429, NULL, " 3600\t");
    assert(schedule.next_us == 3601 * SEC);
    quote_schedule_reconnect(&schedule, 60 * SEC);
    assert(schedule.next_us == 3601 * SEC);
    assert(quote_schedule_wakeup(&schedule, true) == 1800 * SEC);
    assert(quote_schedule_wakeup(&schedule, false) == 1800 * SEC);
    assert(!quote_schedule_expire(&schedule, 1800 * SEC - 1));
    assert(quote_schedule_expire(&schedule, 1800 * SEC));
    assert(!quote_schedule_expire(&schedule, 1801 * SEC));
    assert(quote_schedule_wakeup(&schedule, false) == INT64_MAX);
    assert(quote_schedule_wakeup(&schedule, true) == 3601 * SEC);
    record_result(&schedule, 3601 * SEC, true, 200, "Thu, 24 Dec 2026 00:59:51 GMT", NULL);
    assert(schedule.next_us == 3610 * SEC && !schedule.not_before_us);

    schedule = (quote_schedule_t){0};
    record_result(&schedule, 0, false, 503, "Wed, 23 Dec 2026 23:59:50 GMT",
                  "Thu, 24 Dec 2026 00:02:00 GMT");
    assert(schedule.next_us == 130 * SEC);
    record_result(&schedule, 130 * SEC, false, 429, NULL, "Thu, 24 Dec 2026 00:05:00 GMT");
    assert(schedule.next_us == 310 * SEC);

    const char *invalid[] = {"", "-60", "120s", "4294967296", "Wed, 23 Dec 2026 19:00:00 GMT"};
    for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i) {
        schedule = (quote_schedule_t){0};
        record_result(&schedule, 0, false, 429, "Wed, 23 Dec 2026 20:00:00 GMT", invalid[i]);
        assert(schedule.next_us == 10 * SEC && !schedule.not_before_us);
    }
}

static void check_quote(const char *status, const char *regular, const char *previous_close,
                        const char *extended, const char *session, double change)
{
    char json[512];
    int length = snprintf(json, sizeof(json),
        "{\"FormattedQuoteResult\":{\"FormattedQuote\":[{"
        "\"symbol\":\"" STOCK_SYMBOL "\",\"code\":0,\"curmktstatus\":\"%s\","
        "\"previous_day_closing\":%s,\"ExtendedMktQuote\":%s,\"change\":%s}]}}",
        status, previous_close, extended, regular);
    assert(length > 0 && (size_t)length < sizeof(json));
    cnbc_quote_t quote;
    bool valid = cnbc_parse_quote(json, &quote);
    assert(valid == (session != NULL));
    if (valid) {
        assert(strcmp(quote.session, session) == 0);
        assert(change == 0 ? quote.change == 0 : fabs(quote.change - change) < 1e-9);
    }
}

int main(void)
{
    const char *pre = "{\"type\":\"PRE_MKT\",\"change\":\"-1.25\"}";
    const char *post = "{\"type\":\"POST_MKT\",\"last\":\"345.53\",\"change\":\"-0.14\"}";
    check_quote("REG_MKT", "\"-0.47\"", "342.43", post, "regular", -0.47);
    check_quote("PRE_MKT", "0.47", "342.43", pre, "pre-market", -1.25);
    check_quote("PRE_MKT", "-0.47", "342.43", post, "regular", -0.47);
    check_quote("POST_MKT", "\"+3.24\"", "\"342.43\"", post, "after-hours", 3.10);
    check_quote("CLOSED", "3.24", "342.43", post, "after-hours", 3.10);
    check_quote("POST_MKT", "-1", "100", "{\"type\":\"POST_MKT\",\"last\":99.5,\"change\":0.5}",
                "after-hours", -0.5);
    check_quote("POST_MKT", "1", "100", "{\"type\":\"POST_MKT\",\"last\":100}", "after-hours", 0);
    check_quote("POST_MKT", "1", "100", "{\"type\":\"POST_MKT\",\"last\":99}", "after-hours", -1);
    check_quote("POST_MKT", "\"-0.47\"", "100", "null", "regular", -0.47);
    check_quote("POST_MKT", "0.47", "100", "{\"type\":\"POST_MKT\",\"change\":-1}", "regular", 0.47);
    check_quote("POST_MKT", "0.47", "100", "{\"type\":\"POST_MKT\",\"last\":\"N/A\"}", "regular", 0.47);
    check_quote("POST_MKT", "0.47", "100", "{\"type\":\"POST_MKT\",\"last\":0}", "regular", 0.47);
    check_quote("POST_MKT", "3.24", "null", post, "regular", 3.24);
    check_quote("POST_MKT", "3.24", "0", post, "regular", 3.24);
    check_quote("POST_MKT", "null", "\"NaN\"", post, NULL, 0);
    check_quote("REG_MKT", "\"-1%\"", "100", post, NULL, 0);
    check_quote("REG_MKT", "\"NaN\"", "100", "null", NULL, 0);

    cnbc_quote_t quote;
    assert(!cnbc_parse_quote("{\"FormattedQuoteResult\":", &quote));
    assert(!cnbc_parse_quote("{\"FormattedQuoteResult\":{\"FormattedQuote\":[]}}", &quote));
    check_schedule();
    check_retries();
    check_rate_limits_and_expiry();
    puts("Quote and schedule tests passed");
}
