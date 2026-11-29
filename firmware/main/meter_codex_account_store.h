#pragma once

#include "esp_err.h"
#include "meter_codex_account_worker.h"

/* Storage callbacks for the single owner. ctx belongs to the provider and is unused.
 * Records are opaque here; the worker validates provider format and identity before use.
 * A failed write is never reported as saved. If flash itself fails, its durable state
 * can be indeterminate; do not use an uncommitted replacement in RAM. */
meter_codex_account_restore_t meter_codex_account_store_load(void *ctx, meter_codex_login_session_t *session);
bool meter_codex_account_store_save(void *ctx, const uint8_t *record, size_t size);
bool meter_codex_account_store_erase(void *ctx);

/* Boot-time factory reset, before starting any account or network worker. */
esp_err_t meter_codex_account_store_clear_saved(void);
