#include <stdio.h>
#include <stdlib.h>
#include "../main/meter_wifi_phone_verifier.h"
#include "protocomm_security2.h"

int main(void)
{
    // Synthetic salt with the same nonzero first byte invariant as firmware.
    uint8_t salt[16] = {0x80, 0, 0x42, 0x55}, verifier[384];
    if (!meter_wifi_phone_verifier(salt, "abcdef0123456789abcdef01", verifier)) return 1;
    const protocomm_security2_params_t params = {(const char *)salt, sizeof(salt),
                                                (const char *)verifier, sizeof(verifier)};
    const protocomm_security_t *sec = &protocomm_security2;
    protocomm_security_handle_t security;
    if (sec->patch_ver != 1 || sec->init(&security) != ESP_OK ||
        sec->new_transport_session(security, 1) != ESP_OK) return 1;
    for (int op; (op = getchar()) != EOF;) {
        uint8_t in[512], hdr[2], *plain = NULL, *out = NULL;
        ssize_t plain_len = 0, out_len = 0;
        if (fread(hdr, 1, sizeof(hdr), stdin) != sizeof(hdr)) return 1;
        size_t n = (hdr[0] << 8) | hdr[1];
        if (n > sizeof(in) || fread(in, 1, n, stdin) != n) return 1;
        esp_err_t err = ESP_FAIL;
        if (op == 'r' && sec->new_transport_session(security, 1) != ESP_OK) return 1;
        if (op == 's' || op == 'r') {
            err = sec->security_req_handler(security, &params, 1, in, n, &out, &out_len, NULL);
        } else if (op == 'd' && n > 16) {
            err = sec->decrypt(security, 1, in, n, &plain, &plain_len);
            if (err == ESP_OK) err = sec->encrypt(security, 1, plain, plain_len, &out, &out_len);
        }
        free(plain);
        if (err != ESP_OK) out_len = 0;
        putchar(err == ESP_OK);
        putchar(out_len >> 8);
        putchar(out_len & 255);
        if (out_len) fwrite(out, 1, out_len, stdout);
        fflush(stdout);
        free(out);
    }
    sec->cleanup(security);
    return ferror(stdin) ? 1 : 0;
}
