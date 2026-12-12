#include "meter_phone_trust.h"
#include "nvs.h"
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <openssl/sha.h>
#include <stdatomic.h>

pthread_mutex_t host_storage_lock = PTHREAD_MUTEX_INITIALIZER;
static time_t utc = 1800000000;
static unsigned char pending[200];
static size_t pending_size;
static bool dirty, fail_open, fail_set, fail_commit, fail_get, fail_erase;
static const char *path;
time_t time(time_t *out) { if (out) *out = utc; return utc; }
int nvs_open(const char *s, int mode, nvs_handle_t *h)
{ assert(!strcmp(s,"phone_trust")); (void)mode; *h=1; dirty=false; return fail_open ? 2 : 0; }
int nvs_get_blob(int h, const char *k, void *b, size_t *n)
{
    (void)h; assert(!strcmp(k,"registry"));
    if (fail_get) return 2;
    FILE *f=fopen(path,"rb"); if (!f) return ESP_ERR_NVS_NOT_FOUND;
    unsigned char data[201]; size_t size=fread(data,1,sizeof data,f); fclose(f);
    if (size>*n) return 2;
    memcpy(b,data,size); *n=size; return 0;
}
int nvs_set_blob(int h, const char *k, const void *b, size_t n)
{ (void)h; (void)k; if(fail_set) return 2; assert(n<=sizeof pending); memcpy(pending,b,n); pending_size=n; dirty=true; return 0; }
int nvs_erase_key(int h, const char *k)
{ (void)h; (void)k; if(fail_erase) return 2; dirty=true; pending_size=0; return 0; }
int nvs_commit(int h)
{
    (void)h; if(fail_commit) return 2;
    if(dirty) { if(!pending_size) remove(path); else { FILE *f=fopen(path,"wb"); assert(f); assert(fwrite(pending,1,pending_size,f)==pending_size); fclose(f); } dirty=false; }
    return 0;
}
void nvs_close(int h) { (void)h; dirty=false; }
static void token(unsigned char t[32], unsigned n) { for(unsigned i=0;i<32;i++) t[i]=(unsigned char)(n+i); }
static void check(bool b) { assert(b); }
static atomic_bool stop;
static void *reader(void *arg)
{ unsigned char *t=arg; while(!atomic_load(&stop)) (void)meter_phone_trust_valid(t); return NULL; }
static void *writer(void *arg)
{ unsigned char *t=arg; for(int i=0;i<200;i++) check(meter_phone_trust_save(t)); return NULL; }
int main(int argc, char **argv)
{
    assert(argc==3); path=argv[2]; unsigned char a[32],b[32]; token(a,1); token(b,2);
    if(!strcmp(argv[1],"seed")) { check(meter_phone_trust_save(a)); puts("PASS persistent seed"); return 0; }
    if(!strcmp(argv[1],"resume")) { check(meter_phone_trust_valid(a)); check(meter_phone_trust_clear()); puts("PASS reboot resume and factory-reset/revocation clear"); return 0; }
    if(!strcmp(argv[1],"cleared")) { check(!meter_phone_trust_valid(a)); puts("PASS revocation persists across reboot"); return 0; }
    check(meter_phone_trust_clear()); check(!meter_phone_trust_valid(a));
    check(!meter_phone_trust_save(NULL)); unsigned char zero[32]={0}; check(!meter_phone_trust_save(zero));
    utc=0; check(!meter_phone_trust_save(a)); utc=1800000000;
    check(meter_phone_trust_save(a)); check(meter_phone_trust_valid(a)); check(!meter_phone_trust_valid(b));
    unsigned char stored[200],hash[32]; size_t size=sizeof stored; check(nvs_get_blob(1,"registry",stored,&size)==0); SHA256(a,32,hash);
    check(size==200 && !memcmp(stored+8,hash,32));
    for(size_t i=0;i+32<=size;i++) check(memcmp(stored+i,a,32)!=0);
    utc+=2591999; check(meter_phone_trust_save(a)); utc++; check(!meter_phone_trust_valid(a));
    utc=0; check(!meter_phone_trust_valid(a)); utc=4102444800LL; check(!meter_phone_trust_save(a)); utc=1800000000;
    puts("PASS real SHA-256, digest-only storage, wrong/null/zero token, UTC and absolute expiry");
    check(meter_phone_trust_clear());
    for(unsigned n=1;n<=5;n++) { token(b,n); utc++; check(meter_phone_trust_save(b)); }
    check(!meter_phone_trust_valid(a)); for(unsigned n=2;n<=5;n++) { token(b,n); check(meter_phone_trust_valid(b)); }
    puts("PASS four-entry oldest eviction");
    size=sizeof stored; check(nvs_get_blob(1,"registry",stored,&size)==0);
    const unsigned offsets[]={0,4,5,8+32,8+40,56};
    for(unsigned i=0;i<sizeof offsets/sizeof offsets[0];i++) {
        unsigned char bad[200]; memcpy(bad,stored,200);
        if(offsets[i]==56) memcpy(bad+56,bad+8,32); else bad[offsets[i]]^=255;
        nvs_set_blob(1,"registry",bad,200); nvs_commit(1);
        check(!meter_phone_trust_valid(b)); check(!meter_phone_trust_save(a));
    }
    nvs_set_blob(1,"registry",stored,199); nvs_commit(1); check(!meter_phone_trust_save(a));
    check(meter_phone_trust_clear());
    fail_open=true; check(!meter_phone_trust_save(a)); check(!meter_phone_trust_clear()); fail_open=false;
    fail_set=true; check(!meter_phone_trust_save(a)); fail_set=false;
    fail_commit=true; check(!meter_phone_trust_save(a)); fail_commit=false; check(!meter_phone_trust_valid(a));
    check(meter_phone_trust_save(a)); fail_get=true; check(!meter_phone_trust_valid(a)); check(!meter_phone_trust_save(b)); fail_get=false;
    fail_erase=true; check(!meter_phone_trust_clear()); fail_erase=false;
    fail_commit=true; check(!meter_phone_trust_clear()); fail_commit=false; check(meter_phone_trust_valid(a));
    puts("PASS malformed state and storage failure handling");
    pthread_t r,w; check(!pthread_create(&r,NULL,reader,a)); check(!pthread_create(&w,NULL,writer,a));
    for(int i=0;i<200;i++) check(meter_phone_trust_clear());
    pthread_join(w,NULL); atomic_store(&stop,true); pthread_join(r,NULL);
    check(meter_phone_trust_clear()); check(!meter_phone_trust_valid(a));
    puts("PASS concurrent save/read/revocation and final clear");
    return 0;
}
