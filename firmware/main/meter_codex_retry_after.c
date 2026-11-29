#include "meter_codex_retry_after.h"

#include <stdbool.h>
#include <string.h>

#define DAY_S 86400

static bool digit(char c)
{
    return c >= '0' && c <= '9';
}

static int digits(const char *p, size_t n)
{
    int number = 0;
    for (size_t i = 0; i < n; ++i) {
        if (!digit(p[i])) {
            return -1;
        }
        number = number * 10 + (p[i] - '0');
    }
    return number;
}

static bool leap_year(int64_t year)
{
    return year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
}

static int64_t year_start(int64_t year)
{
    int64_t prev = year - 1;
    return prev * 365 + prev / 4 - prev / 100 + prev / 400 - 719162;
}

static const int month_start[] = {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334, 365};

static int64_t date_days(int64_t year, int month, int day)
{
    return year_start(year) + month_start[month] + (month >= 2 && leap_year(year)) + day - 1;
}

static int64_t rfc850_year(int year, int month, int day, int second,
                           int64_t received_day, int received_second)
{
    int64_t current = 1970 + received_day / 146097 * 400 + received_day % 146097 / 366;
    while (year_start(current + 1) <= received_day) {
        ++current;
    }

    /* Choose the latest occurrence no more than 50 calendar years ahead. */
    int64_t limit = current + 50;
    int64_t candidate = limit / 100 * 100 + year;
    int64_t boundary = date_days(current, month, day);
    if (month == 1 && day == 29 && !leap_year(current)) {
        second = 0;  /* March 1 is the first receipt date beyond February 29. */
    }
    if (candidate > limit || (candidate == limit && (boundary > received_day ||
        (boundary == received_day && second > received_second)))) {
        candidate -= 100;
    }
    return candidate;
}

static uint64_t date_delay(const char *p, size_t n, uint64_t received)
{
    static const char *const weekdays[] = {
        "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday", "Sunday",
    };
    static const char months[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
    const char *month, *time;
    int day, year;
    size_t weekday_len = 3;
    bool short_year = false;

    if (n == 29 && memcmp(p + 3, ", ", 2) == 0 && p[7] == ' ' && p[11] == ' ' &&
        p[16] == ' ' && memcmp(p + 25, " GMT", 4) == 0) {
        day = digits(p + 5, 2);
        month = p + 8;
        year = digits(p + 12, 4);
        time = p + 17;
    } else if (n >= 30 && n <= 33 && memcmp(p + n - 24, ", ", 2) == 0 &&
               p[n - 20] == '-' && p[n - 16] == '-' && p[n - 13] == ' ' &&
               memcmp(p + n - 4, " GMT", 4) == 0) {
        weekday_len = n - 24;
        day = digits(p + n - 22, 2);
        month = p + n - 19;
        year = digits(p + n - 15, 2);
        time = p + n - 12;
        short_year = true;
    } else if (n == 24 && p[3] == ' ' && p[7] == ' ' && p[10] == ' ' && p[19] == ' ') {
        month = p + 4;
        day = p[8] == ' ' ? digits(p + 9, 1) : digits(p + 8, 2);
        time = p + 11;
        year = digits(p + 20, 4);
    } else {
        return 0;
    }

    int m = 0;
    while (m < 12 && memcmp(month, months + 3 * m, 3) != 0) {
        ++m;
    }
    int hour = digits(time, 2), min = digits(time + 3, 2), sec = digits(time + 6, 2);
    if (m == 12 || day < 1 || day > 31 || year < 0 || time[2] != ':' || time[5] != ':' ||
        hour < 0 || hour > 23 || min < 0 || min > 59 || sec < 0 || sec > 60 ||
        (sec == 60 && (hour != 23 || min != 59))) {
        return 0;
    }

    int second = hour * 3600 + min * 60 + sec;
    int64_t received_day = received / DAY_S;
    int received_second = received % DAY_S;
    int64_t y = short_year ? rfc850_year(year, m, day, second, received_day, received_second) : year;
    if (y < 1970 || day > month_start[m + 1] - month_start[m] + (m == 1 && leap_year(y))) {
        return 0;
    }
    int64_t days = date_days(y, m, day);
    if (days < received_day) {
        return 0;
    }
    const char *weekday = weekdays[(days + 3) % 7];  /* Unix epoch was Thursday. */
    if ((short_year && strlen(weekday) != weekday_len) || memcmp(p, weekday, weekday_len) != 0) {
        return 0;
    }

    /* A leap second maps to the next representable Unix second. */
    int64_t delay = (days - received_day) * DAY_S + second - received_second;
    return delay > 0 ? (uint64_t)delay : 0;
}

uint64_t meter_codex_retry_after(const char *value, uint64_t received_at_utc)
{
    if (!value) {
        return 0;
    }
    value += strspn(value, " \t");
    size_t n = strlen(value);
    while (n && (value[n - 1] == ' ' || value[n - 1] == '\t')) {
        --n;
    }
    if (n && digit(value[0])) {
        uint64_t delay = 0;
        for (size_t i = 0; i < n; ++i) {
            if (!digit(value[i])) {
                return 0;
            }
            unsigned d = value[i] - '0';
            delay = delay > (UINT64_MAX - d) / 10 ? UINT64_MAX : delay * 10 + d;
        }
        return delay;
    }
    return received_at_utc ? date_delay(value, n, received_at_utc) : 0;
}
