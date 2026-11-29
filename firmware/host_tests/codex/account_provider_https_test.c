#define main https_fixture_main
#include "../codex_https/openssl_test.c"
#undef main

#include "meter_codex_account_provider.h"

int main(int argc, char **argv)
{
    assert(argc == 2);
    signal(SIGPIPE, SIG_IGN);
    ca_file = argv[1];
    meter_codex_https_clock_t clock = {.trusted_utc = utc};
    static meter_codex_account_provider_t provider = {.post = meter_codex_https_post_form};
    provider.post_ctx = &clock;
    meter_codex_login_challenge_t challenge;
    assert(!meter_codex_account_provider_begin(&provider, &challenge)); /* wrong reply verification URI */
    assert(meter_codex_account_provider_begin(&provider, &challenge));
    assert(challenge.expires_in_s == 90 && challenge.interval_s == 7 && !strcmp(challenge.user_code, "WXYZ-1234"));
    static meter_codex_login_session_t session, rotated, rejected;
    assert(meter_codex_account_provider_poll(&provider, challenge.device_code, challenge.device_code_size, &session) == METER_CODEX_LOGIN_POLL_PENDING);
    assert(meter_codex_account_provider_poll(&provider, challenge.device_code, challenge.device_code_size, &session) == METER_CODEX_LOGIN_POLL_AUTHORIZED);
    assert(meter_codex_account_provider_refresh(&provider, &session, &rotated) == METER_CODEX_REFRESH_RENEWED);
    assert(meter_codex_account_provider_refresh(&provider, &rotated, &rejected) == METER_CODEX_REFRESH_REAUTH_REQUIRED);
    assert(!rejected.size);
    meter_codex_account_fields_t f;
    assert(meter_codex_account_provider_inspect(&provider, &rotated, &f));
    assert(f.token_size == 6 && !memcmp(rotated.bytes + f.token_offset, "step-2", 6));
}
