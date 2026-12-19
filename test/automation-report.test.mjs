import test from 'node:test';
import assert from 'node:assert/strict';
import {readFileSync, mkdtempSync, writeFileSync, rmSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join} from 'node:path';
import {spawnSync} from 'node:child_process';

test('production Wi-Fi report appends V6 and preserves independently signed fallbacks within TX budget',()=>{
  const source=readFileSync(new URL('../firmware/main/transport_wifi_http.c',import.meta.url),'utf8');
  const report=source.slice(source.indexOf('static void report_settings('),source.indexOf('static void receive_settings('));
  const directory=mkdtempSync(join(tmpdir(),'automation-report-'));
  try {
    writeFileSync(join(directory,'test.c'),`
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#define CONFIG_METER_ACCOUNT_BUTTON_GPIO18 1
#define ESP_OK 0
typedef void *esp_http_client_handle_t;
static char panel_session[17]="abababababababab", acknowledged[17]="0123456789abcdef";
static bool accepted=true;
static int mode;
static char signed_text[400];
static void esp_fill_random(void *p,size_t n) {(void)p;(void)n;}
static void bytes_to_hex(void *p,size_t n,char *out) {(void)p;(void)n;(void)out;}
static int esp_lv_adapter_lock(int n) {(void)n;return 0;}
static void esp_lv_adapter_unlock(void) {}
static int meter_ui_remote_state(char *dst,size_t size,const char *ack,bool ok) {
  return snprintf(dst,size,"100:1:1:127:27:27:%s:%d:%080d:rb:np0",ack,ok,0);
}
static int meter_github_request(char *dst,size_t size) {
  return snprintf(dst,size,"|4294967295|gh-%044d",0);
}
static char meter_widget_active(void) {return 'r';}
static int meter_ui_automation_state(char *dst,size_t size) {
  if(mode==1) return -1;
  return snprintf(dst,size,"%s",mode==2 ? "xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx" : "1-1439-1438-100-1561-3600-1-1-1440-100");
}
static bool settings_mac(const char *kind,const char *nonce,const char *text,char proof[65]) {
  (void)kind;(void)nonce;strcpy(signed_text,text);memset(proof,'a',64);proof[64]=0;return true;
}
static void esp_http_client_set_header(void *client,const char *key,const char *value) {
  (void)client;
  if (!strstr(key,"Proof")) assert(!strcmp(value,signed_text));
  printf("%s\\t%s\\n",key,value);
}
${report}
int main(int argc,char **argv) {mode=argc>1?atoi(argv[1]):0;report_settings(NULL,"synthetic-nonce");}
`);
    const binary=join(directory,'report');
    const compile=spawnSync('cc',['-std=c11','-Wall','-Wextra','-Werror',join(directory,'test.c'),'-o',binary],{encoding:'utf8'});
    assert.equal(compile.status,0,compile.stderr);
    for (const mode of [0,1,2]) {
      const run=spawnSync(binary,[String(mode)],{encoding:'utf8'});
      assert.equal(run.status,0,run.stderr);
      const headers=Object.fromEntries(run.stdout.trimEnd().split(/\r?\n/).map(l=>l.split('\t')));
      const v5=headers['X-Meter-Settings-V5'];
      assert.ok(v5.endsWith('|r'));
      if(mode===0) assert.equal(headers['X-Meter-Settings-V6'],v5+'|1-1439-1438-100-1561-3600-1-1-1440-100');
      else assert.equal(headers['X-Meter-Settings-V6'],undefined);
      assert.equal(headers['X-Meter-Settings-V7-Proof'],mode === 0 ? 'a'.repeat(64) : undefined);
      for(const version of ['','-V2','-V3','-V4','-V5',...(mode===0?['-V6']:[])]) {
        assert.ok(headers['X-Meter-Settings'+version]);
        assert.equal(headers['X-Meter-Settings'+version+'-Proof'],'a'.repeat(64));
      }
      const bytes=Object.entries(headers).reduce((n,[k,v])=>n+k.length+v.length+4,0);
      // Reserve 700 bytes for request line, quota authentication, release and standard headers.
      assert.ok(bytes+700 <= +source.match(/buffer_size_tx = (\d+)/)[1],String(bytes));
    }
  } finally {rmSync(directory,{recursive:true,force:true});}
});
