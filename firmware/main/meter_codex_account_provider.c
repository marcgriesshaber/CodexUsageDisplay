#include "meter_codex_account_provider.h"

#include <string.h>
#include "mbedtls/platform_util.h"

#define CLIENT_CAP 256
#define URI_CAP 512
#define ACCOUNT_CAP 128
#define ACCESS_CAP 3072
#define REFRESH_CAP 2048

/* A value may expand to three bytes per input byte during form encoding. */
_Static_assert(METER_CODEX_OAUTH_FORM_CAP >= 3 * (CLIENT_CAP + REFRESH_CAP) + sizeof("client_id=&grant_type=refresh_token&refresh_token=") - 1,
    "OAuth refresh form capacity");

#if defined(METER_CODEX_OAUTH_APPROVED) && METER_CODEX_OAUTH_APPROVED == 1
#ifndef METER_CODEX_OAUTH_SCOPE
#define METER_CODEX_OAUTH_SCOPE ""
#endif
static const char client_id[] = METER_CODEX_OAUTH_CLIENT_ID;
static const char device_url[] = METER_CODEX_OAUTH_DEVICE_URL;
static const char token_url[] = METER_CODEX_OAUTH_TOKEN_URL;
static const char verify_uri[] = METER_CODEX_OAUTH_VERIFICATION_URI;
static const char scope[] = METER_CODEX_OAUTH_SCOPE;
#else
static const char client_id[] = "", device_url[] = "", token_url[] = "", verify_uri[] = "", scope[] = "";
#endif

#define LIT(s) ((span_t){(s), sizeof(s) - 1})
typedef struct { const char *p; size_t n; } span_t;

static bool equal(span_t a, span_t b)
{
    return a.n == b.n && (!a.n || !memcmp(a.p, b.p, a.n));
}

static bool digit(unsigned char c) { return c >= '0' && c <= '9'; }
static bool alnum(unsigned char c)
{
    return digit(c) || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}

static bool printable(span_t s, size_t max, unsigned char min)
{
    if (!s.n || s.n > max) return false;
    for (size_t i = 0; i < s.n; i++) {
        unsigned char c = (unsigned char)s.p[i];
        if (c < min || c > '~') return false;
    }
    return true;
}

static bool https_url(span_t s)
{
    if (!printable(s, URI_CAP, '!') || s.n < 9 || memcmp(s.p, "https://", 8) ||
        strpbrk(s.p, "#\\\"<>`{}|^")) return false;
    size_t i = 8;
    while (alnum((unsigned char)s.p[i]) || s.p[i] == '.' || s.p[i] == '-') i++;
    if (i == 8 || !alnum((unsigned char)s.p[8]) || !alnum((unsigned char)s.p[i - 1])) return false;
    if (s.p[i] == ':') {
        unsigned port = 0;
        while (digit((unsigned char)s.p[++i])) {
            port = 10 * port + (unsigned)(s.p[i] - '0');
            if (port > 65535) return false;
        }
        if (!port) return false;
    }
    return !s.p[i] || s.p[i] == '/' || s.p[i] == '?';
}

const char *meter_codex_account_provider_verification_uri(void)
{
    return printable(LIT(client_id), CLIENT_CAP, ' ') && (!scope[0] || printable(LIT(scope), CLIENT_CAP, ' ')) &&
        https_url(LIT(device_url)) && https_url(LIT(token_url)) && https_url(LIT(verify_uri)) ? verify_uri : NULL;
}

static char *form_add(char *dst, const char *key, span_t value)
{
    static const char hex[] = "0123456789ABCDEF";
    size_t n = strlen(key);
    memcpy(dst, key, n);
    dst += n;
    for (size_t i = 0; i < value.n; i++) {
        unsigned char c = (unsigned char)value.p[i];
        if (alnum(c) || c == '-' || c == '_' || c == '.' || c == '*') *dst++ = (char)c;
        else if (c == ' ') *dst++ = '+';
        else {
            *dst++ = '%';
            *dst++ = hex[c >> 4];
            *dst++ = hex[c & 15];
        }
    }
    return dst;
}

typedef struct { char *p, *end; } json_t;

static void whitespace(json_t *j)
{
    while (j->p < j->end && strchr(" \t\r\n", *j->p)) j->p++;
}

static bool take(json_t *j, char c)
{
    whitespace(j);
    if (j->p == j->end || *j->p != c) return false;
    j->p++;
    return true;
}

static bool hex4(json_t *j, unsigned *value)
{
    *value = 0;
    if (j->end - j->p < 4) return false;
    for (unsigned i = 0; i < 4; i++) {
        unsigned char c = (unsigned char)*j->p++;
        if (c >= 'A' && c <= 'F') c += 'a' - 'A';
        if (!digit(c) && (c < 'a' || c > 'f')) return false;
        *value = 16 * *value + (unsigned)(digit(c) ? c - '0' : c - 'a' + 10);
    }
    return true;
}

/* Decode in the response buffer so no credential copies go through the heap. */
static bool string(json_t *j, span_t *s)
{
    if (!take(j, '"')) return false;
    char *start = j->p, *out = start;
    while (j->p < j->end) {
        unsigned c = (unsigned char)*j->p++;
        if (c == '"') {
            *s = (span_t){start, (size_t)(out - start)};
            return true;
        }
        if (c < 0x20) return false;
        if (c == '\\') {
            if (j->p == j->end) return false;
            c = (unsigned char)*j->p++;
            if (c == 'u') {
                if (!hex4(j, &c)) return false;
                if (c >= 0xd800 && c <= 0xdbff) {
                    unsigned low;
                    if (j->end - j->p < 2 || j->p[0] != '\\' || j->p[1] != 'u') return false;
                    j->p += 2;
                    if (!hex4(j, &low) || low < 0xdc00 || low > 0xdfff) return false;
                    c = 0x10000 + ((c - 0xd800) << 10) + low - 0xdc00;
                } else if (c >= 0xdc00 && c <= 0xdfff) return false;
                if (c >= 0x10000) *out++ = (char)(0xf0 | (c >> 18));
                if (c >= 0x800) *out++ = (char)((c >= 0x10000 ? 0x80 : 0xe0) | ((c >> 12) & 63));
                if (c >= 0x80) *out++ = (char)((c >= 0x800 ? 0x80 : 0xc0) | ((c >> 6) & 63));
                if (c >= 0x80) c = 0x80 | (c & 63);
            } else {
                const char *escapes = "\"\\/bfnrt";
                const char *match = strchr(escapes, (int)c);
                if (!match) return false;
                c = (unsigned char)"\"\\/\b\f\n\r\t"[match - escapes];
            }
        } else if (c >= 0x80) {
            if (c < 0xc2 || c > 0xf4) return false;
            unsigned left = c < 0xe0 ? 1 : c < 0xf0 ? 2 : 3;
            if ((size_t)(j->end - j->p) < left) return false;
            unsigned next = (unsigned char)*j->p;
            if ((c == 0xe0 && next < 0xa0) || (c == 0xed && next >= 0xa0) ||
                (c == 0xf0 && next < 0x90) || (c == 0xf4 && next >= 0x90)) return false;
            while (left--) {
                *out++ = (char)c;
                c = (unsigned char)*j->p++;
                if (c < 0x80 || c > 0xbf) return false;
            }
        }
        *out++ = (char)c;
    }
    return false;
}

static bool digits(json_t *j)
{
    const char *start = j->p;
    while (j->p < j->end && digit((unsigned char)*j->p)) j->p++;
    return j->p != start;
}

static bool number(json_t *j, span_t *s)
{
    char *start = j->p;
    if (j->p < j->end && *j->p == '-') j->p++;
    if (j->p < j->end && *j->p == '0') j->p++;
    else if (!digits(j)) return false;
    if (j->p < j->end && *j->p == '.') {
        j->p++;
        if (!digits(j)) return false;
    }
    if (j->p < j->end && (*j->p == 'e' || *j->p == 'E')) {
        j->p++;
        if (j->p < j->end && (*j->p == '-' || *j->p == '+')) j->p++;
        if (!digits(j)) return false;
    }
    *s = (span_t){start, (size_t)(j->p - start)};
    return true;
}

static bool skip_value(json_t *j, unsigned depth)
{
    whitespace(j);
    if (!depth || j->p == j->end) return false;
    span_t ignored;
    char c = *j->p;
    if (c == '"') return string(j, &ignored);
    if (c == '{' || c == '[') {
        j->p++;
        char end = c == '{' ? '}' : ']';
        if (take(j, end)) return true;
        do {
            if (c == '{' && (!string(j, &ignored) || !take(j, ':'))) return false;
            if (!skip_value(j, depth - 1)) return false;
        } while (take(j, ','));
        return take(j, end);
    }
    const char *lit = c == 'n' ? "null" : c == 't' ? "true" : c == 'f' ? "false" : NULL;
    if (!lit) return number(j, &ignored);
    size_t n = strlen(lit);
    if ((size_t)(j->end - j->p) < n || memcmp(j->p, lit, n)) return false;
    j->p += n;
    return true;
}

enum { DEVICE, USER, VERIFY, COMPLETE, EXPIRES, INTERVAL, TYPE, ACCESS, REFRESH, ACCOUNT, ERROR, FIELD_COUNT };
static const char *const keys[FIELD_COUNT] = {
    "device_code", "user_code", "verification_uri", "verification_uri_complete", "expires_in", "interval",
    "token_type", "access_token", "refresh_token", "account_id", "error",
};
#define FIELD(f) (1U << (f))

static unsigned parse(char *body, size_t size, unsigned allowed, span_t fields[FIELD_COUNT])
{
    if (!size || size > METER_CODEX_OAUTH_BODY_CAP || memchr(body, 0, size)) return 0;
    json_t j = {body, body + size};
    span_t seen_keys[32];
    unsigned count = 0, seen = 0;
    if (!take(&j, '{')) return 0;
    do {
        span_t key;
        if (count == sizeof(seen_keys) / sizeof(seen_keys[0]) || !string(&j, &key) || !take(&j, ':')) return 0;
        for (unsigned i = 0; i < count; i++) if (equal(key, seen_keys[i])) return 0;
        seen_keys[count++] = key;
        unsigned f = 0;
        while (f < FIELD_COUNT && !equal(key, (span_t){keys[f], strlen(keys[f])})) f++;
        if (f == FIELD_COUNT) {
            if (!skip_value(&j, 8)) return 0;
        } else {
            if (!(allowed & FIELD(f))) return 0;
            whitespace(&j);
            if (!(f == EXPIRES || f == INTERVAL ? number(&j, &fields[f]) : string(&j, &fields[f]))) return 0;
            seen |= FIELD(f);
        }
    } while (take(&j, ','));
    if (!take(&j, '}')) return 0;
    whitespace(&j);
    return j.p == j.end ? seen : 0;
}

static uint32_t positive(span_t s, uint32_t max)
{
    uint32_t n = 0;
    for (size_t i = 0; i < s.n; i++) {
        if (!digit((unsigned char)s.p[i])) return 0;
        unsigned next = (unsigned)(s.p[i] - '0');
        if (n > max / 10 || (n == max / 10 && next > max % 10)) return 0;
        n = n * 10 + next;
    }
    return n <= max ? n : 0;
}

static bool user_code(span_t s)
{
    if (!s.n || s.n >= METER_CODEX_USER_CODE_CAP) return false;
    bool has_alnum = false;
    for (size_t i = 0; i < s.n; i++) {
        if (alnum((unsigned char)s.p[i])) has_alnum = true;
        else if (s.p[i] != '-') return false;
    }
    return has_alnum;
}

static bool bearer(span_t s)
{
    if (!s.n || s.n > ACCESS_CAP) return false;
    size_t i = 0;
    while (i < s.n && s.p[i] && (alnum((unsigned char)s.p[i]) || strchr("-._~+/", s.p[i]))) i++;
    if (!i) return false;
    while (i < s.n && s.p[i] == '=') i++;
    return i == s.n;
}

static bool bearer_type(span_t s)
{
    if (s.n != sizeof("bearer") - 1) return false;
    for (size_t i = 0; i < s.n; i++) {
        unsigned char c = (unsigned char)s.p[i];
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
        if (c != (unsigned char)"bearer"[i]) return false;
    }
    return true;
}

/* Bind the versioned record to the approved client and token endpoint across upgrades. */
#define RECORD_MAGIC "MCO1"
#define RECORD_PREFIX (sizeof(RECORD_MAGIC) - 1 + sizeof(client_id) + sizeof(token_url))
#define RECORD_HEADER (RECORD_PREFIX + 6)
static const char record_magic[] = RECORD_MAGIC;

static bool record_read(const meter_codex_login_session_t *s, meter_codex_account_fields_t *f, span_t *refresh)
{
    if (!s || s->size < RECORD_HEADER || s->size > sizeof(s->bytes) || !meter_codex_account_provider_verification_uri()) return false;
    const char *b = (const char *)s->bytes;
    if (memcmp(b, record_magic, sizeof(record_magic) - 1) ||
        memcmp(b + sizeof(record_magic) - 1, client_id, sizeof(client_id)) ||
        memcmp(b + sizeof(record_magic) - 1 + sizeof(client_id), token_url, sizeof(token_url))) return false;
    size_t offset = RECORD_HEADER;
    span_t v[3];
    for (unsigned i = 0; i < 3; i++) {
        const uint8_t *len = s->bytes + RECORD_PREFIX + 2 * i;
        size_t n = ((size_t)len[0] << 8) | len[1];
        if (n > s->size - offset) return false;
        v[i] = (span_t){b + offset, n};
        offset += n;
    }
    if (offset != s->size || !printable(v[0], ACCOUNT_CAP, '!') || !bearer(v[1]) ||
        (v[2].n && !printable(v[2], REFRESH_CAP, ' '))) return false;
    *f = (meter_codex_account_fields_t){.account_offset = RECORD_HEADER, .account_size = v[0].n,
        .token_offset = RECORD_HEADER + v[0].n, .token_size = v[1].n};
    *refresh = v[2];
    return true;
}

bool meter_codex_account_provider_inspect(void *ctx, const meter_codex_login_session_t *s,
    meter_codex_account_fields_t *f)
{
    (void)ctx;
    span_t unused;
    *f = (meter_codex_account_fields_t){0};
    return record_read(s, f, &unused);
}

static bool token_reply(char *body, size_t size, span_t last_account, span_t last_refresh,
    meter_codex_login_session_t *out)
{
    span_t fields[FIELD_COUNT] = {0};
    const unsigned required = FIELD(ACCOUNT) | FIELD(ACCESS) | FIELD(TYPE);
    unsigned seen = parse(body, size, required | FIELD(REFRESH) | FIELD(EXPIRES), fields);
    if ((seen & required) != required || !bearer_type(fields[TYPE]) || !bearer(fields[ACCESS]) ||
        !printable(fields[ACCOUNT], ACCOUNT_CAP, '!') || (last_account.n && !equal(last_account, fields[ACCOUNT])) ||
        ((seen & FIELD(REFRESH)) && !printable(fields[REFRESH], REFRESH_CAP, ' ')) ||
        ((seen & FIELD(EXPIRES)) && !positive(fields[EXPIRES], UINT32_MAX))) return false;
    span_t v[] = {fields[ACCOUNT], fields[ACCESS], (seen & FIELD(REFRESH)) ? fields[REFRESH] : last_refresh};
    if (RECORD_HEADER + v[0].n + v[1].n + v[2].n > sizeof(out->bytes)) return false;
    uint8_t *b = out->bytes;
    memcpy(b, record_magic, sizeof(record_magic) - 1);
    memcpy(b + sizeof(record_magic) - 1, client_id, sizeof(client_id));
    memcpy(b + sizeof(record_magic) - 1 + sizeof(client_id), token_url, sizeof(token_url));
    size_t offset = RECORD_HEADER;
    for (unsigned i = 0; i < 3; i++) {
        b[RECORD_PREFIX + 2 * i] = (uint8_t)(v[i].n >> 8);
        b[RECORD_PREFIX + 2 * i + 1] = (uint8_t)v[i].n;
        if (v[i].n) memcpy(b + offset, v[i].p, v[i].n);
        offset += v[i].n;
    }
    out->size = offset;
    return true;
}

static bool configured(const meter_codex_account_provider_t *p)
{
    return p && p->post && meter_codex_account_provider_verification_uri();
}

static int post(meter_codex_account_provider_t *p, const char *url, char *end, size_t *size)
{
    *size = 0;
    int status = p->post(p->post_ctx, url, p->form, (size_t)(end - p->form), p->body, sizeof(p->body), size);
    mbedtls_platform_zeroize(p->form, sizeof(p->form));
    return status;
}

bool meter_codex_account_provider_begin(void *ctx, meter_codex_login_challenge_t *out)
{
    meter_codex_account_provider_t *p = ctx;
    mbedtls_platform_zeroize(out, sizeof(*out));
    if (!configured(p)) return false;
    char *end = form_add(p->form, "client_id=", LIT(client_id));
    if (scope[0]) end = form_add(end, "&scope=", LIT(scope));
    size_t size;
    int status = post(p, device_url, end, &size);
    const unsigned required = FIELD(DEVICE) | FIELD(USER) | FIELD(VERIFY) | FIELD(EXPIRES);
    span_t f[FIELD_COUNT] = {0};
    unsigned seen = status == 200 ? parse(p->body, size, required | FIELD(INTERVAL) | FIELD(COMPLETE), f) : 0;
    uint32_t expires = positive(f[EXPIRES], METER_CODEX_LOGIN_MAX_LIFETIME_S);
    uint32_t interval = positive(f[INTERVAL], METER_CODEX_LOGIN_MAX_LIFETIME_S);
    bool ok = (seen & required) == required && expires && (!(seen & FIELD(INTERVAL)) || interval) &&
        equal(f[VERIFY], LIT(verify_uri)) && user_code(f[USER]) && printable(f[DEVICE], sizeof(out->device_code), ' ');
    if (ok) {
        memcpy(out->user_code, f[USER].p, f[USER].n);
        memcpy(out->device_code, f[DEVICE].p, f[DEVICE].n);
        out->device_code_size = f[DEVICE].n;
        out->expires_in_s = expires;
        out->interval_s = interval;
    }
    mbedtls_platform_zeroize(p->body, sizeof(p->body));
    return ok;
}

meter_codex_login_poll_result_t meter_codex_account_provider_poll(void *ctx, const uint8_t *code,
    size_t code_size, meter_codex_login_session_t *out)
{
    meter_codex_account_provider_t *p = ctx;
    mbedtls_platform_zeroize(out, sizeof(*out));
    span_t code_span = {(const char *)code, code_size};
    if (!configured(p) || !code || !printable(code_span, METER_CODEX_DEVICE_CODE_CAP, ' ')) return METER_CODEX_LOGIN_POLL_FAILED;
    char *end = form_add(p->form, "client_id=", LIT(client_id));
    end = form_add(end, "&grant_type=", LIT("urn:ietf:params:oauth:grant-type:device_code"));
    end = form_add(end, "&device_code=", code_span);
    size_t size;
    int status = post(p, token_url, end, &size);
    meter_codex_login_poll_result_t result = METER_CODEX_LOGIN_POLL_FAILED;
    if (status == 200) {
        if (token_reply(p->body, size, (span_t){0}, (span_t){0}, out)) result = METER_CODEX_LOGIN_POLL_AUTHORIZED;
    } else if (status == 400) {
        span_t f[FIELD_COUNT] = {0};
        if (parse(p->body, size, FIELD(ERROR), f)) {
            if (equal(f[ERROR], LIT("authorization_pending"))) result = METER_CODEX_LOGIN_POLL_PENDING;
            else if (equal(f[ERROR], LIT("slow_down"))) result = METER_CODEX_LOGIN_POLL_SLOW_DOWN;
            else if (equal(f[ERROR], LIT("access_denied"))) result = METER_CODEX_LOGIN_POLL_DENIED;
            else if (equal(f[ERROR], LIT("expired_token"))) result = METER_CODEX_LOGIN_POLL_EXPIRED;
        }
    } else if (status == METER_CODEX_OAUTH_POST_TIMEOUT) {
        // The login scheduler lowers the polling frequency through its slow_down path.
        result = METER_CODEX_LOGIN_POLL_SLOW_DOWN;
    }
    mbedtls_platform_zeroize(p->body, sizeof(p->body));
    return result;
}

meter_codex_refresh_result_t meter_codex_account_provider_refresh(void *ctx,
    const meter_codex_login_session_t *current, meter_codex_login_session_t *out)
{
    meter_codex_account_provider_t *p = ctx;
    if (current == out) return METER_CODEX_REFRESH_REAUTH_REQUIRED;
    mbedtls_platform_zeroize(out, sizeof(*out));
    meter_codex_account_fields_t old;
    span_t refresh;
    if (!configured(p) || !record_read(current, &old, &refresh) || !refresh.n) return METER_CODEX_REFRESH_REAUTH_REQUIRED;
    char *end = form_add(p->form, "client_id=", LIT(client_id));
    end = form_add(end, "&grant_type=", LIT("refresh_token"));
    end = form_add(end, "&refresh_token=", refresh);
    size_t size;
    int status = post(p, token_url, end, &size);
    meter_codex_refresh_result_t result = METER_CODEX_REFRESH_REAUTH_REQUIRED;
    if (status == 200) {
        span_t account = {(const char *)current->bytes + old.account_offset, old.account_size};
        if (token_reply(p->body, size, account, refresh, out)) result = METER_CODEX_REFRESH_RENEWED;
    } else if (status == 0 || status == METER_CODEX_OAUTH_POST_TIMEOUT || status == 408 || status == 429 ||
               (status >= 500 && status <= 599)) {
        result = METER_CODEX_REFRESH_RETRY_LATER;
    }
    mbedtls_platform_zeroize(p->body, sizeof(p->body));
    return result;
}
