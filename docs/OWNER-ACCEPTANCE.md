# Standalone acceptance on the owner's Waveshare (not yet run)

For the ESP32-S3-Touch-AMOLED-2.16 only. Record the board revision, build/commit, package profile, and result for each test. Do not attach credentials, screenshots of keyboard input, raw responses, or memory dumps.

**Before connecting:** Validate the package on the PC without `--flash`. The USB beta uses a host; it does not prove standalone Wi-Fi or OTA. The protected package requires a separately approved and correctly provisioned board and a proven USB recovery path ([provisioning](PROVISIONING.md)). Do not bypass a package rejection with a different installer or a forced flash.

| Test | Pass criteria |
| --- | --- |
| First boot and touch | After removing the data cable, the board boots from a USB power adapter. All menus plus Back and Close are visible and reliable with a finger on the real panel. |
| Switch Wi-Fi | Connect to a dedicated 2.4 GHz test network. Attempt a change with a wrong password. The device explains the failure and keeps the previous network. It reconnects after both device restart and access point power cycling. |
| Display | Change brightness and night mode, restart, and check saved values. Observe idle dimming and burn-in mitigation. Waking the display must not activate a control. |
| Factory reset | Cancel first: settings and Wi-Fi remain. Reopen, confirm physically, and wait for restart: settings reset and the old network is not joined automatically. No full flash erase is required. |
| Later: OTA with test key | Use only an approved test device and two matching test builds. The slot may change only after explicit install approval. An interrupted connection leaves the previous version bootable. Wrong signature, wrong board, and older version do not change the boot target. |
| Later: rollback and recovery | Use a prepared test image with a controlled self-test failure and a verified recovery route. Record the boot version before and after the attempt, then exercise the approved recovery method for the protected board. |
| **Blocked:** live quota | Once authorized device access is proven, compare the screen with the same account at the same time, track each window through reset, and test refresh and sign-in again. Until then, do not import tokens or mark the 24-hour test as passed. |

A 24-hour test counts only with the companion PC off, no relay, and account data demonstrably refreshed. A simulator image or cached value visible for 24 hours does not count.
