#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    char state[12], login[40], code[17];
    bool authenticated;
    struct { char count[11], repo[23], number[11]; } item[3];
} meter_github_t;

// Called under the same LVGL lock as the rest of remote settings.
const meter_github_t *meter_github_view(void);
int meter_github_request(char *dst, size_t size);
void meter_github_receive(uint32_t sequence, const meter_github_t *data);

#define GH_ALNUM "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789"
static inline bool meter_github_action_valid(const char *action)
{
    if (!strcmp(action, "gh-off") || !strcmp(action, "gh-connect")) return true;
    if (strncmp(action, "gh-user-", 8)) return false;
    const char *s = action + 8;
    size_t n = strlen(s);

    return n && n <= 39 && *s != '-' && s[n-1] != '-' && !strstr(s, "--") && strspn(s, GH_ALNUM "-") == n;
}

// Parse only after checking the response MAC. Empty count is unknown, never zero.
static inline bool meter_github_parse(char *text, uint32_t *seq, meter_github_t *out)
{
    char *fields[13];
    for (unsigned i = 0; i < 13; ++i) {
        if (!text) return false;
        fields[i] = text;
        text = strchr(text, '|');
        if (text) *text++ = 0;
    }
    if (text || !*fields[0] || strlen(fields[0]) > 10 || strspn(fields[0], "0123456789") != strlen(fields[0])) return false;
    unsigned long long id = strtoull(fields[0], NULL, 10);
    if (id > UINT32_MAX) return false;
    *seq = (uint32_t)id;
    static const char *const states[] = {"off","username","missing","signin","loading","pending","connected","cached","error","denied","expired",NULL};
    unsigned s = 0;
    while (states[s] && strcmp(fields[1], states[s])) ++s;
    if (!states[s]) return false;
    memset(out, 0, sizeof(*out));
    strcpy(out->state, fields[1]);
    if (strlen(fields[2]) >= sizeof(out->login) || strlen(fields[3]) >= sizeof(out->code)) return false;
    for (unsigned i = 2; i < 4; i++) if (strspn(fields[i], GH_ALNUM "-") != strlen(fields[i])) return false;
    strcpy(out->login, fields[2]);
    out->authenticated = !strcmp(fields[3], "auth") && strcmp(out->state, "pending");
    if (!strcmp(out->state, "pending")) strcpy(out->code, fields[3]);
    if (strcmp(out->state, "connected") && strcmp(out->state, "cached")) return true;
    if (!*out->login) return false;
    for (unsigned i = 0; i < 3; i++) {
        char **f = &fields[4 + 3*i];
        if (!*f[0] || strlen(f[0]) > 10 || strlen(f[1]) > 22 || strlen(f[2]) > 10 ||
            strspn(f[0], "0123456789") != strlen(f[0]) || strspn(f[1], GH_ALNUM "-._") != strlen(f[1]) ||
            strspn(f[2], "0123456789") != strlen(f[2]) || (!!strcmp(f[0], "0") != !!*f[1]) || !!*f[1] != !!*f[2]) return false;
        strcpy(out->item[i].count, f[0]);
        strcpy(out->item[i].repo, f[1]);
        strcpy(out->item[i].number, f[2]);
    }
    return true;
}
#undef GH_ALNUM
