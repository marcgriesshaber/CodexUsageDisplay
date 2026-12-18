#include "meter_automation_store.h"
#include "nvs.h"
#include <assert.h>

static char saved[100], pending[100];
static size_t saved_size, pending_size;
static int fail_open, fail_set, fail_commit;
static bool opened;

esp_err_t nvs_open(const char *space, int mode, nvs_handle_t *h)
{
    assert(!strcmp(space,"display"));
    assert(mode==NVS_READONLY || mode==NVS_READWRITE);
    if (fail_open) return -1;
    assert(!opened);
    opened=true; *h=1;
    return ESP_OK;
}
esp_err_t nvs_get_blob(nvs_handle_t h,const char *key,void *dst,size_t *size)
{
    assert(opened && h==1 && !strcmp(key,DISPLAY_AUTOMATION));
    if (!saved_size || *size<saved_size) return -1;
    memcpy(dst,saved,saved_size); *size=saved_size;
    return ESP_OK;
}
esp_err_t nvs_set_blob(nvs_handle_t h,const char *key,const void *src,size_t size)
{
    assert(opened && h==1 && !strcmp(key,DISPLAY_AUTOMATION) && size<=sizeof(pending));
    if (fail_set) return -1;
    memcpy(pending,src,size); pending_size=size;
    return ESP_OK;
}
esp_err_t nvs_commit(nvs_handle_t h)
{
    assert(opened && h==1);
    if (fail_commit) return -1;
    memcpy(saved,pending,pending_size); saved_size=pending_size;
    return ESP_OK;
}
void nvs_close(nvs_handle_t h) { assert(opened && h==1); opened=false; pending_size=0; }

static void same(meter_automation_t a,meter_automation_t b)
{
    assert(a.enabled==b.enabled && a.start==b.start && a.end==b.end &&
        a.cap==b.cap && a.zone==b.zone && a.seconds==b.seconds && a.minutes==b.minutes && a.offline_cap==b.offline_cap);
}
int main(void)
{
    meter_automation_t defaults=METER_AUTOMATION_DEFAULT;
    same(meter_automation_load(),defaults);
    meter_automation_t a={1,0,1439,5,1561,3600,1440,10};
    assert(meter_automation_save(a));
    same(meter_automation_load(),a); /* Fresh load models reboot, no cached state. */
    assert(!strcmp(saved,"2:1-0-1439-5-1561-3600-1440-10"));
    fail_open=1;
    assert(!meter_automation_save(defaults));
    same(meter_automation_load(),defaults);
    fail_open=0; fail_set=1;
    assert(!meter_automation_save(defaults));
    same(meter_automation_load(),a);
    fail_set=0; fail_commit=1;
    assert(!meter_automation_save(defaults));
    same(meter_automation_load(),a);
    fail_commit=0;
    assert(meter_automation_save(defaults)); /* Same atomic write used by factory reset. */
    same(meter_automation_load(),defaults);
    strcpy(saved,"1:1-0-1439-5-1561-3600"); saved_size=strlen(saved)+1;
    meter_automation_t migrated = a; migrated.minutes=0;
    same(meter_automation_load(),migrated);
    assert(meter_automation_save(meter_automation_load()));
    assert(!strcmp(saved,"2:1-0-1439-5-1561-3600-0-10"));
    const char *bad[]={"2:1-0-1439-5-1561-3600", "2:1-0-1439-5-1561-3600-1441-10",
        "2:1-0-1439-5-1561-3600-1-4", "2:1-0-1439-5-1561-3600-01-10", "1:1-0-0-10-0-0", "1:01-0-1439-5-0-3",
        "1:1-0-1439-5-1562-3600", "1:1-0-1439-5-0-2", "1:1-0-1439-5-0-3-extra"};
    for (unsigned i=0;i<sizeof(bad)/sizeof(*bad);i++) {
        strcpy(saved,bad[i]); saved_size=strlen(saved)+1;
        same(meter_automation_load(),defaults);
    }
    memset(saved,'x',sizeof(saved)); saved_size=sizeof(saved);
    same(meter_automation_load(),defaults);
    saved_size=64;
    same(meter_automation_load(),defaults);
    memcpy(saved,"1:1-0-1439-5-0-3\0x",19); saved_size=19;
    same(meter_automation_load(),defaults);
    a.cap=101;
    assert(!meter_automation_save(a));
    assert(!opened);
    puts("automation persistence passed");
    return 0;
}
