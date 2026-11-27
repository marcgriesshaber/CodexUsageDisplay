# USB-Baseline und Wiederherstellung

**Nur für das Waveshare ESP32-S3-Touch-AMOLED-2.16.** Das ist die importierte Host-abhängige Testfirmware, kein Release für den standalone Betrieb. Keine produktiven WLAN- oder OpenAI-Zugangsdaten eingeben. Vor dem ersten Flash mit Besitzerfreigabe exakte Revision und Hersteller-Recovery-Image sichern; kein Flash bei abweichendem Modell. Siehe [Waveshare Board-Dokumentation](https://docs.waveshare.com/ESP32-S3-Touch-AMOLED-2.16).

## Windows – USB-Test am Besitzergerät (noch nicht ausgeführt)

### Ohne Build aus einem vertrauenswürdigen USB-Paket

ZIP entpacken, PowerShell im entpackten Ordner öffnen. Python 3.10+ vorausgesetzt:

```powershell
py .\install-display.py --port COM5
py -m pip install esptool==4.12.0
py .\install-display.py --port COM5 --flash
```

Den tatsächlichen COM-Port einsetzen. Der erste Aufruf prüft Layout und
Prüfsummen, greift aber nicht auf das Gerät zu. Erst `--flash` schreibt. Die
SHA-256-Prüfung erkennt Beschädigung, authentifiziert aber kein fremdes Paket.
Nur ein selbst gebautes oder vom Projekt auf vertrauenswürdigem Weg erhaltenes
Paket verwenden. Bei bestehender Firmware zuerst die Recovery-Hinweise lesen.

### Aus dem Quellcode bauen

Git, VS Code und die offizielle Espressif-ESP-IDF-Erweiterung mit **ESP-IDF 5.5.5** installieren. Im ESP-IDF-Terminal des sauberen Checkouts:

```powershell
idf.py -C firmware set-target esp32s3
idf.py -C firmware build
```

USB-C-Datenkabel verbinden, Port im Geräte-Manager feststellen; `COM5` ist ein Platzhalter. Wenn kein Port erscheint: nach Upstream-Anleitung **BOOT** halten, USB-Datenkabel verbinden, **BOOT** loslassen und erneut nachsehen. Vor dem Schreiben prüfen, ob auf dem Gerät nur eine ersetzbare Baseline liegt. Flash überschreibt Bootloader, Partitionslayout und App in den unten genannten Bereichen.

```powershell
idf.py -C firmware -p COM5 flash monitor
```

`Ctrl+]` beendet den Monitor. Erst Boot, Bild (480×480), Touch und stabile USB-Stromversorgung prüfen, dann den Bericht aktualisieren. Kein `erase-flash` und keine eFuse-Aktion. Meldet die Baseline einen fehlenden Host, ist das bei diesem Test erwartbar.

## Recovery zur Waveshare-Projektbaseline

Den gleichen Commit und die gepinnte ESP-IDF-Umgebung verwenden; mit BOOT wie oben in den Download-Modus wechseln. Alternativ das gesicherte Baseline-Paket entpacken, Hashes prüfen und aus dem entpackten Verzeichnis im ESP-IDF-Terminal den vom Build erzeugten `flash_args` verwenden:

```powershell
python -m esptool --chip esp32s3 --port COM5 write_flash "@flash_args"
```

Das Paket ist keine Kopie des ab Werk gelieferten Hersteller-Images. Dieses separat nach Waveshare-Dokumentation sichern und wiederherstellen, falls der Werksstand benötigt wird. Nicht bei aktiviertem Secure Boot oder Flash Encryption verwenden. Weder USB-Schreiben noch die Rückkehr zum Werkszustand wurden auf einem Gerät getestet.

| Offset aus `flasher_args.json` | Ausgabe |
|---|---|
| `0x0` | `bootloader/bootloader.bin` |
| `0x8000` | `partition_table/partition-table.bin` |
| `0x10000` | `codex_usage_meter.bin` |

## Build ohne angeschlossenes Gerät

```bash
docker run --rm -v "$PWD:/src" -w /src/firmware \
  espressif/idf@sha256:a9231d0697ab8f7517cc072e93b7c83e04907bfbfba80b6440d7dbbf90665cf2 \
  bash -ec 'idf.py set-target esp32s3; idf.py build; idf.py size'
git diff --exit-code -- firmware/dependencies.lock
```
