# Version 1: USB, WLAN und OTA

**Ziel für das erste stabile Release, keine Gerätefreigabe.** Die flashbare USB-Vorschau braucht einen Windows-Begleitdienst. Im getrennten, geschützten Entwicklungsprofil sind WLAN-Eingabe per Touch und signierte OTA-Updates implementiert. Ein eigener Codex-Login, Token-Erneuerung und der direkte Abruf des Abonnementkontingents fehlen. Die Profile und ihre Prüfgrenzen sind in der [Abnahmematrix](AC-AUDIT.md) getrennt aufgeführt.

## Einmalige Installation und WLAN

1. Unter Windows das passende USB-Paket entpacken und die **mitgelieferte** Anleitung verwenden. Neue Vorschaupakete erlauben die interaktive Portauswahl, ältere benötigen `--port COM…`. Ohne `--flash` wird nur das Paket geprüft. Das geschützte Paket erlaubt keinen Schreibvorgang.
2. Am Gerät `WLAN einrichten` wählen. Nur nach physischer Freigabe startet der zeitlich begrenzte, zufällig passwortgeschützte Setup-Hotspot. Das Telefon verbindet sich lokal und wählt das 2,4-GHz-Heimnetz. ESP-IDF Unified Provisioning mit Security 2 ist der bevorzugte Weg; vor Festlegung Smartphone-Client und Gerätefluss praktisch prüfen. Falls das nicht verlässlich funktioniert, WLAN-Eingabe direkt per Touch statt eines unverschlüsselten Webformulars.
3. Neue WLAN-Daten erst nach erfolgreicher Verbindung übernehmen; bei Fehler alte Einstellungen erhalten. Nach Erfolg oder Timeout Setup schließen. Reconnect ohne PC, Netzwerkwechsel erneut physisch freigeben. Codex-Anmeldung separat, nach Gate 0; kein OpenAI- oder GitHub-Token im WLAN-Setup.

Das optionale Entwicklungsprofil `METER_WIFI_STANDALONE` startet statt des
PC-Transports den eigenständigen WLAN-Dienst. `Settings → Wi-Fi` bietet dann
die direkte Eingabe am Gerät für WPA2-kompatible 2,4-GHz-Netze mit einem
ASCII-Netznamen und einer ASCII-Passphrase. Das Passwort wird nicht angezeigt.
Erst nach IPv4-Verbindung wird die neue Konfiguration gespeichert; die
Wiederverbindung läuft im Hintergrund. Zusätzlich startet **Set up with phone** auf Wunsch einen dreiminütigen, passwortgeschützten Geräte-Hotspot für die iOS-App **ESP SoftAP Provisioning**. Das ist kein Browserportal. [Bedienung und Testgrenzen](DISPLAY-UI.md); [Vergleich der Kontingentquellen](QUOTA-OPTIONS.md).
Die Eingabe bleibt gesperrt, solange verschlüsselter Speicher oder dessen
Schlüssel fehlen. Die gewöhnliche USB-Vorschau provisionsiert diesen Speicher
nicht; sie bleibt unverändert PC-abhängig. Das verschlüsselte Profil nicht auf
ein unvorbereitetes Board flashen: Vorbereitung, Wiederherstellungsweg und
ausdrückliche Freigabe für irreversible Schritte fehlen noch.

## OTA: Freigegebene Versionen, keine Builds von jedem Commit

Ein getrenntes Entwicklungsprofil (`firmware/sdkconfig.ota-development`) definiert
die Flash-Grundlage: 4 MiB Factory-App, zwei 4-MiB-OTA-Slots und `otadata`. Die
Adressen von NVS, PHY und der Factory-App bleiben gleich. Die bisherige, im
Firmwarecode nicht genutzte SPIFFS-Partition entfällt in diesem Profil. Bei
zusätzlich aktiviertem OTA, eingebettetem öffentlichem Prüfschlüssel und gesetzter
Release-URL baut die App mit HTTPS-Download, Signaturprüfung und Rollback.
Die App bestätigt einen vorläufigen Start nach der lokalen Initialisierung von
NVS, Display und Transport; ein realer Boot- und Rollback-Test fehlt noch.
Ein vorhandenes USB-Vorschaulayout lässt sich nicht per OTA migrieren.
Das Profil ist **nicht** für das aktuelle USB-Release oder produktives Flashen
freigegeben. Den regulären Build und seine Partitionstabelle ändert es nicht.

`scripts/ota-manifest.py` erzeugt und prüft das signierte Artefakt lokal
(Python 3.11+, OpenSSL). Es bindet stabile Version, Board-ID, Dateiname, Größe
und SHA-256 des Images an eine abgesetzte ECDSA-P-256/SHA-256-Signatur. Der
private Schlüssel bleibt außerhalb von Repo und Artefaktordner. Das Entwicklungsprofil
mit Testschlüssel ist kein Release; keine dieser Testdateien veröffentlichen.

Aus `Einstellungen → Softwareupdate` oder einer periodischen Hintergrundprüfung ermittelt das Gerät die neueste freigegebene stabile Version. v1 installiert erst nach Bestätigung am Gerät. Version, Modell, Hash und Länge sind Teil eines signierten Manifests. Das Gerät prüft HTTPS, Signatur, Kompatibilität und Version, schreibt ausschließlich in die inaktive OTA-Partition und startet erst nach vollständiger Verifikation neu. Zwei OTA-Slots und `otadata` von der USB-Erstinstallation an. Die neue App bestätigt den Start nach lokalen Selbsttests (UI, Konfigurationszugriff, Netzwerk-Task); eine vorübergehende Internet-/Codex-Störung darf kein Rollback auslösen. Bei fehlgeschlagenem Start zurück auf die letzte funktionierende App. USB-Recovery bleibt erhalten. Keine eFuse-Schritte ohne separate Freigabe.

### Downloadquelle und Datenschutz

**Empfehlung bei öffentlichem Quellcode:** Dasselbe Repository liefert signierte OTA-Images und Manifest über GitHub Releases. Kein zweites Repository, kein PAT auf dem Gerät und kein eigener Update-Server. Wenn der Quellcode privat bleiben soll, ist ein getrenntes, öffentlich lesbares Release-Repo eine Alternative. Veröffentlichung und Sichtbarkeitswechsel brauchen ausdrücklich die Freigabe des Besitzers. OpenAI- und WLAN-Secrets gehören niemals in Builds.

Alternativen: Private Release-Downloads brauchen GitHub-Anmeldung mit Leserechten; dafür müsste das Gerät zusätzlich ein GitHub-Credential schützen und erneuern. Nicht empfohlen. Signiertes lokales Update vom Handy erlaubt vollständig private Dateien, erfüllt aber nicht den Wunsch, dass das Gerät die aktuelle Firmware selbst zieht. Für ein dauerhaft privates Release muss diese Entscheidung erneut getroffen werden.

## GitHub Actions

- PRs und `main`: gepinnter ESP-IDF-Build, Windows-Tests, Simulator-Smoke-Test und Prüfung, dass das USB-Paket gültig ist und beschädigte Images vor dem Schreiben zurückgewiesen werden. Kein Upload von temporären Screenshots: Das GitHub-Actions-Artefaktkontingent dieses Kontos war erschöpft und hatte den ansonsten erfolgreichen Job rot gemacht.
- Stabiler Release: separater, explizit freigegebener Vorgang; Build, Versionsprüfung, Signierung, USB-ZIP, OTA-Image und Manifest. Keine Signier- oder Publiziercredentials in PR-Jobs; kein automatisches Veröffentlichen aus einem PR. Nur die freigegebenen OTA-Dateien in den getrennten Downloadkanal kopieren.
- Vor dem ersten Release auf dem realen Board prüfen: Einrichtung per Smartphone und erneute Verbindung nach Stromverlust; USB-Erstinstallation; gültiges OTA; falsche Signatur/Board/Version; Abbruch mitten im Download; Rollback nach fehlerhaftem Start und USB-Recovery. Budget-Authentifizierung und vollständige Abnahme bleiben in den bestehenden Issues.

Referenzen: [ESP-IDF OTA](https://docs.espressif.com/projects/esp-idf/en/v5.5/esp32s3/api-reference/system/ota.html), [Unified Provisioning](https://docs.espressif.com/projects/esp-idf/en/v5.5/esp32s3/api-reference/provisioning/provisioning.html), [GitHub Release-Dateien](https://docs.github.com/en/rest/releases/assets).
