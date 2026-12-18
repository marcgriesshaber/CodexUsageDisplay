#include "meter_automation.h"
#include <assert.h>
#include <limits.h>

static time_t stamp(int y, unsigned m, unsigned d, unsigned h, unsigned min)
{
    return (time_t)(meter_automation_day(y,m,d)*86400 + h*3600 + min*60);
}

int main(void)
{
    meter_automation_t a = METER_AUTOMATION_DEFAULT, b;
    assert(meter_automation_valid(a));
    char state[80];
    assert(meter_automation_state(state,sizeof(state),a,0) == (int)strlen("0-1320-420-10-0-0-0-0-0-10"));
    assert(!strcmp(state,"0-1320-420-10-0-0-0-0-0-10"));
    assert(meter_automation_parse("schedule-1-1320-420-10-0", a, &b));
    a = b;
    assert(meter_automation_parse("carousel-3",a,&b) && b.seconds == 3 && b.enabled == 1);
    assert(meter_automation_parse("carousel-3600",b,&b) && b.seconds == 3600);
    assert(meter_automation_parse("carousel-0",b,&b) && b.seconds == 0);
    assert(meter_automation_parse("schedule-0-0-1439-100-1561",a,&b));
    assert(b.seconds == a.seconds && b.zone == 1561);
    const char *bad[] = {"schedule-01-1320-420-10-0", "schedule-1-01320-420-10-0",
        "schedule-1-1320-420-010-0", "schedule-1-1320-420-10-00",
        "schedule-2-1320-420-10-0", "schedule-1-1440-420-10-0",
        "schedule-1-420-420-10-0", "schedule-1-0-1440-10-0",
        "schedule-1-1320-420-4-0", "schedule-1-1320-420-101-0",
        "schedule-1-1320-420-10-1562", "schedule-1-1320-420-10--1",
        "schedule-1-1320-420-10-0-3", "schedule-1-1320-420-10-0\n",
        "carousel-2", "carousel-1", "carousel-3601", "carousel-03",
        "carousel-+3", "carousel- 3", "carousel-3 ", "carousel-3-0", "carousel-",
        "carousel-999999999999999999999999", "schedule-", "", "other-3"};
    for (unsigned i=0;i<sizeof(bad)/sizeof(*bad);++i) {
        b = a;
        assert(!meter_automation_parse(bad[i],a,&b));
        assert(!memcmp(&a,&b,sizeof(a)));
    }
    assert(!meter_automation_active(a,0));
    assert(!meter_automation_clock(stamp(2024,12,31,23,59)));
    assert(meter_automation_clock(stamp(2025,1,1,0,0)));
    assert(meter_automation_active(a,stamp(2026,1,1,21,0)));
    assert(!meter_automation_active(a,stamp(2026,1,1,20,59)));
    assert(meter_automation_active(a,stamp(2026,1,2,5,59)));
    assert(!meter_automation_active(a,stamp(2026,1,2,6,0)));
    /* Spring skips 02:00; autumn repeats 02:00, both at 01:00 UTC. */
    assert(meter_automation_minute(a,stamp(2026,3,29,0,59)) == 119);
    assert(meter_automation_minute(a,stamp(2026,3,29,1,0)) == 180);
    assert(meter_automation_minute(a,stamp(2026,10,25,0,59)) == 179);
    assert(meter_automation_minute(a,stamp(2026,10,25,1,0)) == 120);
    assert(meter_automation_minute(a,stamp(2025,3,30,1,0)) == 180);
    assert(meter_automation_minute(a,stamp(2028,3,26,1,0)) == 180);
    a.zone = 1;
    assert(meter_automation_minute(a,stamp(2026,1,1,0,0)) == 720);
    a.zone = 1561;
    assert(meter_automation_minute(a,stamp(2026,1,1,23,0)) == 780);
    a.zone = 721; a.start = 60; a.end = 120;
    assert(!meter_automation_active(a,stamp(2026,1,1,0,59)));
    assert(meter_automation_active(a,stamp(2026,1,1,1,0)));
    assert(!meter_automation_active(a,stamp(2026,1,1,2,0)));
    time_t active = stamp(2026,1,1,1,30);
    assert(meter_automation_brightness(a,active,65,false,false,15)==10);
    assert(meter_automation_brightness(a,active,5,true,true,15)==5);
    assert(meter_automation_brightness(a,active,65,true,true,5)==5);
    assert(meter_automation_brightness(a,0,65,true,false,15)==20);
    assert(meter_automation_brightness(a,0,5,false,true,15)==5);
    assert(meter_automation_brightness(a,0,65,true,true,15)==10);
    meter_automation_state(state,sizeof(state),a,active);
    assert(!strcmp(state,"1-60-120-10-721-0-1-1-0-10"));
    char small[3];
    int length=meter_automation_state(small,sizeof(small),a,active);
    assert(length==(int)strlen(state) && !strcmp(small,"1-"));
    assert(meter_automation_state(NULL,0,a,active)==length);
    uint32_t since = UINT32_MAX-1000;
    assert(!meter_automation_due(3,1998,&since,false));
    assert(meter_automation_due(3,1999,&since,false));
    assert(!meter_automation_due(3,5000,&since,true) && since==5000);
    assert(!meter_automation_due(3,7999,&since,false));
    assert(meter_automation_due(3,8000,&since,false));
    assert(!meter_automation_due(0,100000,&since,false) && since==100000);
    assert(meter_automation_parse("offline-1440-100",a,&b));
    assert(b.minutes == 1440 && b.offline_cap == 100 && b.seconds == a.seconds && b.enabled == a.enabled);
    assert(meter_automation_parse("offline-0-5",b,&b) && b.minutes == 0);
    const char *offline_bad[] = {"offline-01-10", "offline-1441-10", "offline-1-4",
        "offline-1-101", "offline-1-010", "offline-1", "offline-1-10-0", "offline--1-10",
        "offline-1-10\n", "offline-1-+10", "offline-999999999999-10"};
    for (unsigned i=0;i<sizeof(offline_bad)/sizeof(*offline_bad);++i)
        assert(!meter_automation_parse(offline_bad[i],a,&b));
    a.minutes = 1; a.offline_cap = 10;
    meter_automation_connection_t c = {0};
    uint64_t start = (uint64_t)UINT32_MAX - 1000;
    meter_automation_connection(&c, false, start);
    assert(meter_automation_offline_brightness(a,&c,start+59999,false,65)==65);
    meter_automation_connection(&c, false, start+59999); /* retries do not reset */
    assert(meter_automation_offline_brightness(a,&c,start+60000,false,65)==10);
    assert(meter_automation_offline_brightness(a,&c,start+60000,true,65)==65);
    assert(meter_automation_offline_brightness(a,&c,start+60000,false,5)==5);
    /* Offline is one ceiling: reconnection preserves schedule/night/idle. */
    a.offline_cap = 50;
    int composed = meter_automation_brightness(a,active,65,true,true,15);
    assert(composed == 10);
    assert(meter_automation_offline_brightness(a,&c,start+60000,false,composed)==10);
    a.offline_cap = 10;
    meter_automation_connection(&c, true, start+60001);
    assert(meter_automation_offline_brightness(a,&c,start+60001,false,20)==20);
    meter_automation_connection(&c, false, start+60002);
    assert(meter_automation_offline_brightness(a,&c,start+60003,false,65)==65);
    a.minutes = 1440;
    assert(meter_automation_offline_brightness(a,&c,start+60002+86400000ULL,false,65)==10);
    assert(meter_automation_offline_brightness(a,&c,start+(1ULL<<34),false,65)==10);
    a.minutes = 0;
    assert(meter_automation_offline_brightness(a,&c,start+(1ULL<<34),false,65)==65);
    puts("automation policy passed");
    return 0;
}
