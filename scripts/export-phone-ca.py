#!/usr/bin/env python3
"""Read only the display's public local CA over USB; never installs trust."""
import argparse
import hashlib
from pathlib import Path
import ssl
import sys
import time


def export(port, timeout=10):
    import serial  # pyserial; install separately in your chosen Python environment

    # Set control lines before opening. Do not reset the board or enter ROM mode.
    with serial.Serial(port=None, baudrate=115200, timeout=0.25,
                       write_timeout=2) as usb:
        usb.dtr = False
        usb.rts = False
        usb.port = port
        usb.open()
        usb.write(b"METER_PHONE_CA?\n")
        deadline = time.monotonic() + timeout
        started = False
        pem = bytearray()
        while time.monotonic() < deadline:
            line = usb.read_until(b"\n", 256).strip(b"\r\n")
            if line == b"METER_PHONE_CA_UNAVAILABLE":
                raise ValueError("CA unavailable: start phone settings after Wi-Fi and clock synchronization")
            if line == b"METER_PHONE_CA_V1":
                started = True
                pem.clear()
            elif started and line == b"METER_PHONE_CA_END":
                text = pem.decode("ascii")
                if (not text.startswith("-----BEGIN CERTIFICATE-----\n") or
                        not text.endswith("-----END CERTIFICATE-----\n") or
                        text.count("-----BEGIN CERTIFICATE-----") != 1):
                    raise ValueError("Invalid public certificate framing")
                return ssl.PEM_cert_to_DER_cert(text)
            elif started and line:
                pem.extend(line + b"\n")
                if len(pem) > 1200:
                    raise ValueError("Oversized or interrupted public certificate export")
        raise ValueError("USB export timed out; close other serial monitors and retry")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", required=True, help="Explicit display port, e.g. COM5 or /dev/ttyACM0")
    parser.add_argument("--out", type=Path, required=True, help="New DER .cer file (will not overwrite)")
    args = parser.parse_args()
    try:
        der = export(args.port)
        with args.out.open("xb") as output:
            output.write(der)
        print(f"Public CA saved to {args.out}")
        print(f"SHA-256: {hashlib.sha256(der).hexdigest()}")
    except (OSError, ValueError, ImportError) as error:
        print(f"Export failed: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
