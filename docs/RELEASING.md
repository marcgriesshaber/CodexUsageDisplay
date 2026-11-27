# Releases und öffentliche Sichtbarkeit

## Vor einem Sichtbarkeitswechsel

- **Geheimnisse und private Inhalte separat prüfen.** `gitleaks git --redact=100 --log-opts='--all'` deckt die lokal verfügbaren Git-Refs ab. Zusätzlich GitHub-Issues, Kommentare, Reviews, Actions-Logs und vorhandene Artefakte prüfen; die Sichtbarkeitsänderung betrifft nicht nur den aktuellen Quellbaum. Auffällige Zugangsdaten widerrufen und betroffene Historie prüfen. Ein erfolgreicher Scan ist keine Garantie.
- Keine Wi-Fi-Daten, `auth.json`, API-/GitHub-Tokens, unbereinigten Serienlogs oder privaten OTA-Schlüssel committen. Releases aus einem sauberen Checkout ohne lokale SDK-Konfiguration bauen. Der öffentliche OTA-Prüfschlüssel darf eingecheckt werden; der private Signierschlüssel nicht.
- Vor öffentlicher Veröffentlichung Drittanbieterhinweise, binäre Lizenzpflichten, Bilder, Namen und Marken prüfen. Der Besitzer entscheidet über Sichtbarkeit und Freigabe. Nach Umstellung Branch-Schutz und Secret-Scanning neu prüfen.

## Versionierte USB-Vorschau (kein OTA)

1. Nach Review und Merge auf erfolgreiches `CI` für den exakten `main`-Commit warten. Einen annotierten Pre-Release-Tag auf diesen Commit setzen, z. B. `v0.1.0-beta.1`. Tags nie auf spätere Commits verschieben.
2. Unter **Actions → Versioned USB preview → Run workflow** den Branch `main` wählen und den bestehenden Tag eingeben. Der Workflow fordert grüne CI auf demselben Commit, übernimmt die Version in die Firmware und erzeugt USB-ZIP mit Installer und SHA-256-Datei.
3. Der Workflow erstellt nur einen **unveröffentlichten Entwurf**, mit einem Warnhinweis zur USB-Vorschau und von GitHub erzeugten Änderungsnotizen. Vor der Veröffentlichung: nutzerrelevante Änderungen, bekannte Einschränkungen, Board-Kompatibilität, Installation und Wiederherstellung prüfen bzw. ergänzen; Lizenzhinweise und Prüfsummen kontrollieren. Nur nach Freigabe und einem USB-Test auf dem Zielgerät veröffentlichen. Ein Preview bleibt ausdrücklich die hostabhängige Testfirmware, kein produktiver Codex- oder OTA-Release.

## Erstes stabiles Release und OTA (noch nicht verfügbar)

Die Preview-Pipeline akzeptiert absichtlich keine stabilen Tags. Erst wenn [die V1-Anforderungen](V1-DELIVERY.md) abgenommen sind, wird aus demselben geprüften Commit auch ein signiertes OTA-Image mit signiertem Manifest erzeugt. Geräte laden nur ausdrücklich veröffentlichte stabile Versionen, keine Entwürfe, CI-Builds oder Prereleases. Bei öffentlichem Quellrepo ist kein zweites Repository erforderlich. Der aktuelle USB-Workflow lädt keine OTA-Dateien hoch und verwendet keine Signaturschlüssel.
