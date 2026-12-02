# USB-Installation und Wiederherstellung

**Nur für das Waveshare ESP32-S3-Touch-AMOLED-2.16 mit Begleitdienst.** Vor dem ersten Flash exakte Revision und passendes Hersteller-Recovery-Image sichern. Das USB-Paket für 1.1.0 richtet zwei OTA-Slots ein und behält WLAN- und Kopplungsdaten in NVS. Danach kannst du weitere Updates unter **Settings → Software update** prüfen und bestätigen. Für die Wiederherstellung dasselbe oder ein neueres `USB-ota.zip` per USB flashen. Das setzt den Boot-Slot auf die im ZIP enthaltene Factory-App zurück. [Waveshare Board-Dokumentation](https://docs.waveshare.com/ESP32-S3-Touch-AMOLED-2.16).

## Windows – per USB flashen

### Ohne Build aus einem vertrauenswürdigen USB-Paket

ZIP entpacken, PowerShell im entpackten Ordner öffnen. Python 3.10+ vorausgesetzt:

```powershell
py .\install-display.py
```

Die veröffentlichte `v0.1.0-beta.2` hat den älteren Installer: dort ist `--port COM5` auch bei der Prüfung erforderlich. Die folgenden Schritte mit Portauswahl und Balken gelten für das neue Vorschaupaket.

Dieser Aufruf prüft Layout und Prüfsummen, braucht kein esptool und greift
nicht auf das Gerät zu. Die SHA-256-Prüfung erkennt Beschädigungen, authentifiziert
aber kein fremdes Paket. Nur ein selbst gebautes oder vom Projekt auf
vertrauenswürdigem Weg erhaltenes Paket verwenden. Ein geschütztes
Provisionierungspaket ist ausschließlich zur Prüfung; es verweigert `--flash`.

Das Flashen überschreibt Bootloader, Partitionstabelle und App. Nicht auf
einem Board mit Secure Boot oder Flash-Verschlüsselung verwenden. Erst nach
Besitzerfreigabe und geprüfter Wiederherstellung das Display per
USB-C-Datenkabel anschließen und in PowerShell ausführen:

```powershell
py .\install-display.py --flash
```

Für diesen Schritt braucht Python `venv` und `ensurepip` sowie Internetzugriff
auf PyPI. Erst nach Eingabe von `INSTALL` lädt der Installer die festgelegte
esptool-Version (`4.12.0`) in eine temporäre Python-Umgebung. Sie wird danach
entfernt; eine manuelle Aktivierung oder globale Installation ist nicht nötig.

Den zum Display gehörenden COM-Port vorher im Windows-Geräte-Manager
identifizieren (bei Unklarheit das Display ab- und wieder anstecken und die
Liste vergleichen). Nach dem Umstecken die Portauswahl neu starten. Die USB-Liste
erkennt nicht das Boardmodell. Die Nummer des passenden Ports eingeben, auch
wenn nur einer angezeigt wird. In der Portauswahl bricht eine leere Eingabe
oder `Ctrl+C` vor dem Schreiben ab. Wird kein Port gefunden, USB-Datenkabel
und Download-Modus prüfen (siehe unten). Bei bekanntem Port im interaktiven
Terminal: `py .\install-display.py --flash --port COM5` (`COM5`
ersetzen). Erst `--flash` erlaubt das Schreiben. Der Balken zeigt den von esptool gemeldeten Schreibfortschritt **pro Image**. 100 % allein ist keine Erfolgsmeldung: Die Prüfung muss ebenfalls abgeschlossen sein. Das Kabel erst nach Abschluss trennen
und danach prüfen, ob das Display startet.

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
