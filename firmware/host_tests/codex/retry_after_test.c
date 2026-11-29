#ifdef NDEBUG
#undef NDEBUG
#endif

#include <assert.h>
#include <stdio.h>

#include "meter_codex_poll.h"
#include "meter_codex_retry_after.h"

#define EXAMPLE_UTC UINT64_C(784111777)
#define EXAMPLE_DATE "Sun, 06 Nov 1994 08:49:37 GMT"
#define TOO_LARGE "18446744073709551616"

int main(void)
{
    const struct {
        const char *value;
        uint64_t received, delay;
    } cases[] = {
        {NULL, 0, 0}, {"", 1, 0}, {" \t", 1, 0}, {"0", 0, 0},
        {" \t0003600\t ", 0, 3600}, {"000000000000000000000000001", 0, 1},
        {"18446744073709551614", 0, UINT64_MAX - 1},
        {"18446744073709551615", 0, UINT64_MAX}, {TOO_LARGE, 0, UINT64_MAX},
        {"99999999999999999999999999999999999999999999", 0, UINT64_MAX},
        {TOO_LARGE "s", 1, 0}, {"+3", 1, 0}, {"-3", 1, 0}, {"3.5", 1, 0},
        {"3, 5", 1, 0}, {"3 5", 1, 0}, {"3\r\n", 1, 0}, {"\v3", 1, 0},

        {EXAMPLE_DATE, EXAMPLE_UTC - 35, 35},
        {"Sunday, 06-Nov-94 08:49:37 GMT", EXAMPLE_UTC - 35, 35},
        {"Sun Nov  6 08:49:37 1994", EXAMPLE_UTC - 35, 35},
        {"\t " EXAMPLE_DATE " \t", EXAMPLE_UTC - 1, 1},
        {EXAMPLE_DATE, EXAMPLE_UTC, 0}, {EXAMPLE_DATE, EXAMPLE_UTC + 1, 0},
        {EXAMPLE_DATE, 0, 0}, {EXAMPLE_DATE, UINT64_MAX, 0},
        {"Sun, 06 Nov 1994 08:49:37 gmt", EXAMPLE_UTC - 1, 0},
        {"Sun, 06 Nov 1994 08:49:37 UTC", EXAMPLE_UTC - 1, 0},
        {"Mon, 06 Nov 1994 08:49:37 GMT", EXAMPLE_UTC - 1, 0},
        {"Sun, 06  Nov 1994 08:49:37 GMT", EXAMPLE_UTC - 1, 0},
        {"Sun, 06 Nov 1994 08:49:37 GMTjunk", EXAMPLE_UTC - 1, 0},
        {"Sun, 06 Nov 1994 08:49:37", EXAMPLE_UTC - 1, 0},
        {"Sun, 00 Nov 1994 08:49:37 GMT", EXAMPLE_UTC - 1, 0},
        {"Sun, 31 Apr 1994 08:49:37 GMT", 1, 0},
        {"Sun, 06 Nov 1994 24:00:00 GMT", EXAMPLE_UTC - 1, 0},
        {"Sun, 06 Nov 1994 08:60:37 GMT", EXAMPLE_UTC - 1, 0},
        {"Sun, 06 Nov 1994 08:49:60 GMT", EXAMPLE_UTC - 1, 0},

        {"Tue, 29 Feb 2000 00:00:00 GMT", 951782399, 1},
        {"Mon, 29 Feb 2100 00:00:00 GMT", 4102444799, 0},
        {"Sat, 31 Dec 2016 23:59:60 GMT", 1483228799, 1},
        {"Fri Dec 31 23:59:59 9999", UINT64_C(253402300798), 1},
        {"Friday, 01-Jan-00 00:00:00 GMT", 4102444799, 1},
        {"Sunday, 29-Nov-76 00:00:00 GMT", 1795910400, 1577923200},
        {"Sunday, 29-Nov-76 00:00:00 GMT", 1795910399, 0},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        assert(meter_codex_retry_after(cases[i].value, cases[i].received) == cases[i].delay);
    }

    meter_codex_poll_t poll;
    meter_codex_poll_init(&poll, 0);
    assert(meter_codex_poll_begin(&poll, 1, true, false));
    assert(meter_codex_poll_complete(&poll, 2, 503, NULL,
                                    meter_codex_retry_after(EXAMPLE_DATE, EXAMPLE_UTC - 7200), 0));
    assert(poll.next_poll_s == 7202);
    assert(!meter_codex_poll_begin(&poll, 7201, true, false));
    assert(!meter_codex_poll_begin(&poll, 7201, true, true));
    assert(meter_codex_poll_begin(&poll, 7202, true, false));
    assert(meter_codex_poll_complete(&poll, 7203, 429, NULL, meter_codex_retry_after(TOO_LARGE, 0), 0));
    assert(poll.next_poll_s == UINT64_MAX);
    assert(!meter_codex_poll_begin(&poll, UINT64_MAX - 1, true, false));
    assert(!meter_codex_poll_begin(&poll, UINT64_MAX - 1, true, true));

    printf("Codex Retry-After cases passed (%zu parse cases plus poll deadlines)\n",
           sizeof(cases) / sizeof(cases[0]));
    return 0;
}
