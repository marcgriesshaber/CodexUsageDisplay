# Change a display's settings from your iPhone

Use this with a paired display on the same home Wi-Fi as the phone. This is not the first-time Wi-Fi setup hotspot. If the display does not have **Settings → Phone settings**, its firmware does not include this feature. Do not forward ports on the router.

## Trust your display

A private IP does not have a publicly trusted certificate. Before scanning the first time:

1. On the display, open **Settings → Phone settings**. Wait for the QR code. The display needs its Wi-Fi connection and a valid clock to prepare HTTPS. Use a DHCP reservation in your router to keep the address stable.
2. Connect this display to your computer by USB and close any serial monitor. In the extracted companion setup package, with Python and `pyserial` installed, run `python scripts/export-phone-ca.py --port COM5 --out meter-ca.cer` (replace `COM5` with the actual port, e.g. `/dev/cu.usbmodem…` on macOS). This copies **only the public certificate** and prints its SHA-256 fingerprint. It does not flash, pair or reset the display.
3. Transfer that file to your iPhone through a trusted channel, for example AirDrop. Install the downloaded certificate profile, then enable it under **Settings → General → About → Certificate Trust Settings** ([Apple instructions](https://support.apple.com/en-us/102390)). Only trust the certificate exported from your own physical display. Never bypass a Safari warning or install a certificate supplied by an unknown website.

## Scan and change settings

1. Open **Settings → Phone settings** again if the code expired. Scan the QR with the iPhone camera, open the link in Safari, then tap **Connect to display**.
2. Compare the six digits on the phone and display. Tap **Codes match** **on the display** only if they match. Someone who merely knows the IP or reuses the link cannot change settings.
3. Use the same Device settings controls as on the laptop. The browser reads the display's actual values. Wi-Fi setup, firmware installation and factory reset still require a physical decision on the display. The phone never receives the host's pairing token or provider credentials.
4. Tap **End phone access** on the phone or **End / Back** on the display when finished. Leaving the QR page (including navigation to a sensitive confirmation screen) ends access. Reopen Phone settings for a new session. QR grants last 90 seconds; pending approval lasts 60 seconds; approved sessions last at most 10 minutes.

## When to renew trust

Each display creates its own P-256 certificate authority and a separate server certificate for its current IP. It discards the signing private key after issuance; only the server key is retained. The root and leaf are valid for one year. A new IP address, expiry, or factory reset requires another USB export: remove the previous profile, install the new one and enable trust again. Certificates are not accounts: possession of the public certificate alone never grants settings access. Firmware does not add flash encryption to an unprotected unit; treat physical access to the board as trusted.
