Run `bash firmware/host_tests/phone_trust/run.sh` with a C11 compiler, pthreads,
and OpenSSL development headers/library installed. The executable compiles the
production registry source directly; only ESP NVS, UTC, newlib locking and the
mbedTLS SHA interface are substituted. SHA-256 is performed by OpenSSL.
Synthetic tokens only. Temporary file-backed NVS survives separate executable
invocations, demonstrating reboot resume and durable reset/revocation. Writes
are pending until commit, and injected failures preserve the previous record.

The concurrency check runs reader, writer and clear operations together, then
verifies a final clear. Operations are serialized: a new enrollment ordered
after revocation can succeed. Owners of enrollment flows must stop those flows
when revoking if later enrollment is unwanted.

No server/UI integration, CMake inclusion, ESP-IDF build, flash, physical reset,
NVS encryption, power-loss behavior of real flash, or device clock validation is
claimed by this suite. main.c calls clear during pending factory reset before
network startup and retains the reset marker on failure. The firmware uses
ESP-IDF newlib's lazy `_lock_t` mutex rather than holding a spinlock over NVS.
The format is fixed-length, versioned and explicitly encoded, with absolute
issued/expiry UTC seconds. UTC must be in [2024-01-01, 2100-01-01); enrollment
also requires room for the entire 30-day lifetime. Clock rollback before any
stored issuance fails closed. No clock means no enrollment or resume; clear
still works. Existing valid enrollment never extends its expiry.
