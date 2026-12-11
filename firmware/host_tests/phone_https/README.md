# Phone HTTP production-handler integration (Linux)

Run `bash firmware/host_tests/phone_https/run.sh` from the repository root.
The historical directory name is retained; the harness uses plain HTTP.
Requires Node.js, Bash, Python 3, a GNU-compatible C compiler, and `libcjson.so.1`
(Debian/Ubuntu package `libcjson1`). No network, credentials or hardware are used.
Build products are temporary and removed on exit.

The harness includes the unchanged production `meter_phone_server.c`, links
production `meter_phone_access.c`, embeds the current public assets with their
production linker symbols, and uses the real cJSON runtime. The cJSON stub is
only an ABI declaration header. Requests have fake headers, queries and receive
chunks of at most seven bytes. IDF tasks, time, randomness, station networking,
HTTP start/stop, socket address, display lock and UI actions are host stubs.
There is no SSL server stub or TLS credential loader.
`meter_phone_trust_valid/save/clear` use an in-memory synthetic 32-byte credential,
expiry deadline and call counters. Expiry/revocation fixtures exercise server
handling of storage rejection; they do not validate production persistence,
credential hashing or trusted-clock behavior. `meter_phone_forget()` remains the
real production display action, not a stub.

Coverage includes the exact fragment-free `http://127.0.0.1/phone` QR URL,
state-held leading-zero PIN, retry after two wrong PINs, lockout after three,
physical reopening, immediate `{}` claim response and session authorization,
one session per grant, denied settings access, real cJSON settings serialization,
brightness action dispatch, foreign-Origin rejection, cancellation, browser end,
90-second grant expiry and 600-second session expiry. Cookies require
`meterphone=...; HttpOnly; SameSite=Strict; Path=/` without Secure. Routes must
contain no pending, status or approve paths. Responses retain security headers
and must not expose the synthetic PIN or session secret in settings or claim JSON.

Remembered-device coverage requires explicit opt-in after a fresh PIN claim:
claim alone neither saves trust nor issues a persistent cookie. Missing, unknown
and previous session credentials cannot enroll; a valid PIN session receives
`{}` and `metertrusted=<64 lowercase hex>; HttpOnly; SameSite=Strict; Path=/phone/resume; Max-Age=2592000`.
The saved synthetic credential matches the cookie and differs from the session.
Unknown, expired and revoked credentials receive 403 without cookies or UI/storage
mutations. Ending access retains trust but blocks resume until physical reopening.
Resume then returns 200 (the httpd default status) and `{}` with a fresh session
cookie, authorizes settings, invalidates the old session and cannot enroll another
credential without PIN. Foreign origins are rejected for remember and resume.
The production physical `meter_phone_forget()` must clear trust; the old cookie
stays rejected after another physical opening. All credentials are synthetic.

The separate `phone_access_test.c` checks core input validation, PIN state,
leading zeroes, lockout, reopening, revocation and exact expiry boundaries.
`browser_retry.cjs` executes the production phone JavaScript in a synthetic DOM,
checks repeated rejection retries, leading-zero request bodies and redirect on success.
The production-handler test separately proves that blocked claims remain denied.

The asynchronous `serve()` task is compiled but not executed. Real HTTP server
lifecycle, interface enforcement, concurrency, entropy, Wi-Fi, LVGL persistence,
phone browser behavior and hardware/account acceptance remain unverified.
No hardware or AC01–AC12 acceptance is implied by host test results.
