#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define METER_CODEX_USER_CODE_CAP 33
#define METER_CODEX_DEVICE_CODE_CAP 512
#define METER_CODEX_SESSION_CAP 4096
#define METER_CODEX_LOGIN_MAX_LIFETIME_S 900U

typedef enum {
    METER_CODEX_LOGIN_IDLE = 0,
    METER_CODEX_LOGIN_REQUESTED,
    METER_CODEX_LOGIN_WAITING,
    METER_CODEX_LOGIN_UNAVAILABLE,
    METER_CODEX_LOGIN_CANCELLED,
    METER_CODEX_LOGIN_EXPIRED,
    METER_CODEX_LOGIN_DENIED,
    METER_CODEX_LOGIN_FAILED,
    METER_CODEX_LOGIN_STORAGE_FAILED,
    METER_CODEX_LOGIN_SAVED,
} meter_codex_login_status_t;

typedef struct {
    char user_code[METER_CODEX_USER_CODE_CAP];
    uint8_t device_code[METER_CODEX_DEVICE_CODE_CAP];
    size_t device_code_size;
    uint32_t expires_in_s;
    uint32_t interval_s;  /* 0 means omitted, not a parsed zero */
} meter_codex_login_challenge_t;

typedef struct {
    uint8_t bytes[METER_CODEX_SESSION_CAP];
    size_t size;
} meter_codex_login_session_t;

typedef enum {
    METER_CODEX_LOGIN_POLL_FAILED = 0,
    METER_CODEX_LOGIN_POLL_PENDING,
    METER_CODEX_LOGIN_POLL_SLOW_DOWN,
    METER_CODEX_LOGIN_POLL_DENIED,
    METER_CODEX_LOGIN_POLL_EXPIRED,
    METER_CODEX_LOGIN_POLL_AUTHORIZED,
} meter_codex_login_poll_result_t;

typedef struct {
    /* Fixed, trusted provider URL. Never use an untrusted reply URL here. */
    const char *verification_uri;
    uint64_t (*monotonic_s)(void *ctx);
    bool (*begin)(void *ctx, meter_codex_login_challenge_t *challenge);
    /* AUTHORIZED must carry a complete, validated session record from the provider. */
    meter_codex_login_poll_result_t (*poll)(void *ctx, const uint8_t *device_code,
                                           size_t size, meter_codex_login_session_t *session);
    /* True only after atomic durable commit to protected storage, readable after reboot.
     * On failure leave any prior session unchanged. Borrowed bytes must not be retained. */
    bool (*persist)(void *ctx, const uint8_t *session, size_t size);
    /* Optional thread-safe owner cancel signal, checked before committing. */
    bool (*cancel_requested)(void *ctx);
    void *ctx;
} meter_codex_login_ops_t;

/* Initialize with {0}. Single-owner; keep ops fixed for the attempt. Calls are synchronous
 * with at most one provider operation per step (plus an authorized commit); callbacks must
 * enforce their own finite timeouts and clear their own buffers without logging secrets.
 * Don't copy the worker state; cancel before discarding an active worker. */
typedef struct {
    meter_codex_login_status_t status;
    uint64_t deadline_s;
    uint64_t next_poll_s;
    meter_codex_login_challenge_t challenge;
} meter_codex_login_t;

typedef struct {
    meter_codex_login_status_t status;
    const char *verification_uri;
    const char *user_code;
    uint32_t remaining_s;
} meter_codex_login_view_t;

/* Call only for an explicit local owner action. No auto-start on boot, tick, or retry. */
bool meter_codex_login_start(meter_codex_login_t *login);
void meter_codex_login_cancel(meter_codex_login_t *login);
void meter_codex_login_step(meter_codex_login_t *login, const meter_codex_login_ops_t *ops);
/* Borrowed for immediate rendering only; remove any rendered copy once no longer waiting. */
meter_codex_login_view_t meter_codex_login_view(const meter_codex_login_t *login,
                                               const meter_codex_login_ops_t *ops);
