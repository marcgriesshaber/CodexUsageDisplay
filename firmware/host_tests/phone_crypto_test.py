"""Run with ESP-IDF v5.5.5 exported and its esp_prov Python requirements installed."""

import os
from importlib import import_module
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory
from typing import BinaryIO, cast

idf = Path(os.environ["IDF_PATH"])
sys.path.insert(0, str(idf / "tools/esp_prov"))
Security2 = import_module("security.security2").Security2

here = Path(__file__).resolve().parent
proto = idf / "components/protocomm"
pbc = idf / "components/protobuf-c/protobuf-c"
crypto = idf / "components/mbedtls/mbedtls"

with TemporaryDirectory() as tmp:
    work = Path(tmp)
    # ESP32 randomness, event and log interfaces are the only platform shims.
    for name, text in {
        "esp_err.h": "#pragma once\n#include <sys/types.h>\ntypedef int esp_err_t;\nenum { ESP_OK, ESP_FAIL, ESP_ERR_NO_MEM, ESP_ERR_INVALID_ARG, ESP_ERR_INVALID_STATE };\n",
        "esp_log.h": "\n".join(f"#define ESP_{m}(...) ((void)0)" for m in ["LOGD", "LOGI", "LOGW", "LOGE", "LOG_BUFFER_HEX_LEVEL"]),
        "esp_check.h": "#define ESP_RETURN_ON_FALSE(x, err, ...) do { if (!(x)) return err; } while (0)\n",
        "esp_event.h": "#pragma once\n#include <stddef.h>\n#define ESP_EVENT_DECLARE_BASE(x)\n#define ESP_EVENT_DEFINE_BASE(x)\n#define esp_event_post(...) ESP_OK\n",
        "esp_random.h": "#pragma once\n#include <sys/random.h>\nstatic inline void esp_fill_random(void *p, size_t n) { if (getrandom(p, n, 0) != (ssize_t)n) abort(); }\n",
    }.items():
        (work / name).write_text(text)
    if "METER_HOST_MBEDCRYPTO" in os.environ:
        lib = Path(os.environ["METER_HOST_MBEDCRYPTO"])
    else:
        subprocess.run(["cmake", "-S", crypto, "-B", work / "mbedtls", "-DENABLE_TESTING=OFF", "-DENABLE_PROGRAMS=OFF"], check=True)
        subprocess.run(["cmake", "--build", work / "mbedtls", "--target", "mbedcrypto", "-j", "4"], check=True)
        lib = work / "mbedtls/library/libmbedcrypto.a"
    exe = work / "phone-crypto-test"
    sources = [here / "phone_crypto_test.c", proto / "src/security/security2.c",
               proto / "src/crypto/srp6a/esp_srp.c", proto / "src/crypto/srp6a/esp_srp_mpi.c",
               pbc / "protobuf-c/protobuf-c.c", *sorted((proto / "proto-c").glob("*.c"))]
    includes = [work, crypto / "include", pbc, proto / "proto-c", proto / "include/security", proto / "include/crypto/srp6a"]
    subprocess.run([os.environ.get("CC", "cc"), "-std=gnu11", "-include", "assert.h",
                    "-DCONFIG_ESP_PROTOCOMM_SUPPORT_SECURITY_VERSION_2=1",
                    *(f"-I{p}" for p in includes), *sources, lib, "-o", exe], check=True)
    with subprocess.Popen([exe], stdin=subprocess.PIPE, stdout=subprocess.PIPE) as peer:
        stdin, stdout = cast(BinaryIO, peer.stdin), cast(BinaryIO, peer.stdout)

        def exchange(op: bytes, data: bytes | str):
            if isinstance(data, str):
                data = data.encode("latin1")
            stdin.write(op + len(data).to_bytes(2, "big") + data)
            stdin.flush()
            header = stdout.read(3)
            assert len(header) == 3, "Security 2 peer exited unexpectedly"
            reply = stdout.read(int.from_bytes(header[1:], "big"))
            return reply if header[0] else None

        assert exchange(b"d", b"fake-home-network and fake-home-password") is None
        wrong = Security2(1, "meter", "abcdef0123456789abcdef00", False)
        challenge = exchange(b"r", wrong.security2_session(None))
        assert challenge is not None
        assert exchange(b"s", wrong.security2_session(challenge.decode("latin1"))) is None
        client = Security2(1, "meter", "abcdef0123456789abcdef01", False)
        first = exchange(b"r", client.security2_session(None))
        assert first is not None
        second = exchange(b"s", client.security2_session(first.decode("latin1")))
        assert second is not None
        assert client.security2_session(second.decode("latin1")) is None
        fixture = b"fake-home-network and fake-home-password"
        encrypted = client.encrypt_data(fixture)
        assert exchange(b"d", encrypted[:-1] + bytes([encrypted[-1] ^ 1])) is None
        reply = exchange(b"d", encrypted)
        assert reply is not None and client.decrypt_data(reply) == fixture
        assert exchange(b"d", encrypted) is None
        stdin.close()
        assert peer.wait() == 0
    print("Security 2: synthetic SRP/AES-GCM round trip, wrong proof, unauthenticated payload, tamper and replay checks passed")
