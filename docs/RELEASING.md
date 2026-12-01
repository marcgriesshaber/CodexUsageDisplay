# Releases und öffentliche Sichtbarkeit

## Vor einem Sichtbarkeitswechsel

- **Geheimnisse und private Inhalte separat prüfen.** `gitleaks git --redact=100 --log-opts='--all'` deckt die lokal verfügbaren Git-Refs ab. Zusätzlich GitHub-Issues, Kommentare, Reviews, Actions-Logs und vorhandene Artefakte prüfen; die Sichtbarkeitsänderung betrifft nicht nur den aktuellen Quellbaum. Auffällige Zugangsdaten widerrufen und betroffene Historie prüfen. Ein erfolgreicher Scan ist keine Garantie.
- Keine Wi-Fi-Daten, `auth.json`, API-/GitHub-Tokens, unbereinigten Serienlogs oder privaten OTA-Schlüssel committen. Releases aus einem sauberen Checkout ohne lokale SDK-Konfiguration bauen. Der öffentliche OTA-Prüfschlüssel darf eingecheckt werden; der private Signierschlüssel nicht.
- Vor öffentlicher Veröffentlichung Drittanbieterhinweise, binäre Lizenzpflichten, Bilder, Namen und Marken prüfen. Der Besitzer entscheidet über Sichtbarkeit und Freigabe. Nach Umstellung Branch-Schutz und Secret-Scanning neu prüfen.

## Setup-Asset für den Begleitdienst

Das Setup-ZIP ist ein **separates** Release-Asset, kein USB-Firmware- oder OTA-Paket. Aus einem sauberen Checkout des überprüften Release-Tags mit grüner CI für genau diesen Commit bauen. Zum Paketieren brauchst du Git und Python 3.10+, für die Prüfung zusätzlich `shasum`, Gitleaks, Node.js 20+ und die [Host-Voraussetzungen](BEGLEITDIENST.md).

```bash
set -e
work=$(mktemp -d)
python3 scripts/package-setup.py "$work/first"
python3 scripts/package-setup.py "$work/second"
cmp "$work/first/CodexMeter-Setup.zip" "$work/second/CodexMeter-Setup.zip"
cmp "$work/first/CodexMeter-Setup.zip.sha256" "$work/second/CodexMeter-Setup.zip.sha256"
(
  cd "$work/first"
  shasum -a 256 -c CodexMeter-Setup.zip.sha256
  python3 -m zipfile -l CodexMeter-Setup.zip
  python3 -m zipfile -e CodexMeter-Setup.zip "$work/extracted"
)
gitleaks dir --redact=100 "$work/extracted"
(
  cd "$work/extracted"
  node scripts/setup.mjs --dry-run
  node scripts/setup.mjs --dry-run --skip-flash
)
```

Der Helfer liest nur ausdrücklich freigegebene, reguläre Dateien aus Git `HEAD`; lokale Änderungen, Schlüssel, Konfiguration, Anmeldedaten, Abhängigkeitencaches und Build-Ausgaben werden nicht eingesammelt. Prüfe vor der Freigabe trotzdem den Inhalt der ausgewählten Dateien auf versehentlich eingecheckte Geheimnisse. In der ZIP-Liste muss `scripts/setup.mjs` direkt unter `scripts/` stehen. Ergänze die Dateiliste im Helfer, wenn Setup oder Begleitdienst neue Laufzeitdateien brauchen. Achte auf die Ausgabe der Dienstprüfung: `--dry-run` kann trotz einer fehlenden Dienstvoraussetzung mit Exitcode 0 enden. Er bestätigt weder USB-Flash noch Konto, Dienstinstallation oder Kopplung.

Der Helfer lädt nichts hoch. Nach Freigabe beide Dateien aus `"$work/first"` **unverändert** als `CodexMeter-Setup.zip` und `CodexMeter-Setup.zip.sha256` an denselben GitHub-Release-Entwurf hängen. Stabile Releases als „Latest“ bereitstellen; Vorschauen als „Pre-release“, nie als „Latest“. Der USB-Vorschauworkflow hängt beide Setup-Dateien automatisch an den Entwurf an. Nach Veröffentlichung beide Downloads aus dem vorgesehenen Kanal ohne Anmeldung prüfen, die Prüfsumme vergleichen und die [Installationsanleitung](BEGLEITDIENST.md#download-ohne-git-checkout-auch-per-ssh) in die Release Notes aufnehmen. Das Setup-Asset ersetzt keine Hardwarefreigabe und macht ein geschütztes Standalone-Paket nicht flashbar.

Wenn der Release-Starter auch USB-Flash anbieten soll, benötigt dasselbe Release zusätzlich das freigegebene, flashbare Begleitfirmware-Paket `CodexUsageDisplay-TAG-USB-baseline.zip` bzw. `CodexUsageDisplay-TAG-USB-preview.zip` (`TAG` durch den exakten Release-Tag ersetzen). Andernfalls funktioniert nur der Pfad `--skip-flash` für ein bereits vorbereitetes Display. Prüfe auch, dass GitHub für die benötigten Assets einen SHA-256-Digest in den Release-Metadaten liefert; die `.sha256`-Datei dient dem manuellen Download.

## Versionierte USB-Vorschau (kein OTA)

1. Nach Review und Merge auf erfolgreiches `CI` für den exakten `main`-Commit warten. Einen annotierten Pre-Release-Tag auf diesen Commit setzen, z. B. `v0.1.0-beta.1`. Tags nie auf spätere Commits verschieben.
2. Unter **Actions → Versioned USB preview → Run workflow** den Branch `main` wählen und den bestehenden Tag eingeben. Standardmäßig prüft der Workflow nur: grüne CI auf genau diesem Commit, eingebettete Versionsnummer, USB-Installer und SHA-256-Prüfsumme. Die Prüfsumme steht in der Zusammenfassung des Laufs; es wird nichts hochgeladen.
3. Mit **Create a GitHub draft** erneut starten. Der Workflow prüft vor dem Upload, dass Tag und `main` weiterhin auf den gebauten Commit zeigen. Er legt unter **Releases** einen **unveröffentlichten Entwurf** mit USB-ZIP, Prüfsumme und automatisch erzeugten Release Notes an. Vorschauen werden nicht als neuestes stabiles Release markiert.
4. Vor **Publish release** die Änderungen, Einschränkungen, Board-Kompatibilität, Installations- und Recovery-Anleitung, Lizenzhinweise und Prüfsummen prüfen. Erst nach separater Freigabe und USB-Test auf dem Zielgerät manuell veröffentlichen. Eine Vorschau bleibt die hostabhängige Testfirmware, kein produktiver Codex- oder OTA-Release.

Vor der Freigabe kann ein berechtigter Maintainer den Entwurf per `--draft --version TAG --dry-run --flash-only` mit dem [Release-Starter](BEGLEITDIENST.md#download-ohne-git-checkout-auch-per-ssh) laden und prüfen. Der öffentliche Installer zeigt den Tag an, bietet den Entwurf aber nicht zur Installation an.

## Erstes stabiles Release und OTA (noch nicht verfügbar)

Die Preview-Pipeline akzeptiert absichtlich keine stabilen Tags. Der getrennte
Kandidatenpfad `scripts/package-stable-release.sh` prüft den stabilen Tag gegen
`main` und den grünen CI-Lauf desselben Commits. Er baut aus diesem Commit das
gemeinsame Profil für geschütztes Standalone-WLAN und signiertes OTA mit Rollback,
erstellt das USB-Provisionierungspaket, signiert das OTA-Manifest lokal und prüft
die Signatur. Der private
Schlüssel bleibt beim Besitzer; er wird weder in den Build-Container noch zu
GitHub übertragen. `--draft` erlaubt einen unveröffentlichten GitHub-Entwurf mit
Release Notes. Ohne die Option erstellt das Skript nur lokale Dateien.

```bash
METER_OTA_ASSET_REPO=OWNER/PUBLIC-ASSETS bash scripts/package-stable-release.sh OWNER/REPO v1.0.0 /secure/ota-signing.pem /path/to/new-output-dir
```

Das Skript verlangt ein öffentliches, aktives OTA-Ziel. Ohne explizites Ziel prüft es das Quellrepo und bricht bei einem privaten Repo ab. Tag, CI und optionaler Entwurf bleiben im Quellrepo. Bei getrenntem Ziel nach Freigabe nur `ota-manifest.json`, `ota-manifest.sig` und `codex_usage_meter.bin` unverändert im stabilen Release des Asset-Repos bereitstellen, als neuestes Release markieren und alle drei Downloads ohne Anmeldung prüfen. Das Skript veröffentlicht nichts und ändert keine Sichtbarkeit.

Das ZIP `CodexUsageDisplay-v1.0.0-USB-provisioning.zip` ist **nur zur Prüfung**.
Es enthält unverschlüsselte Build-Artefakte, keine fertigen Installations- oder
Recovery-Images. Der Installer verweigert `--flash`; der Bootloader aktiviert die
Flash-Verschlüsselung nicht beim ersten Start. Die getrennte, irreversible
Provisionierung und der verschlüsselte Recovery-Pfad müssen vom Besitzer vor
jedem Hardwaretest freigegeben werden. Siehe [Provisionierung](PROVISIONING.md).

**Nicht veröffentlichen**, solange die [V1-Abnahme](V1-DELIVERY.md) fehlt:
WLAN ohne PC, bestätigter Codex-Kontozugriff, erfolgreiche USB-Erstinstallation,
signiertes OTA auf dem echten Board, Ablehnung falscher Images, Abbruch,
Rollback und USB-Recovery. Die Hardwareabnahme ist kein CI-Ergebnis. Geräte
laden keine Entwürfe oder Vorschauversionen. Das OTA-Ziel wird ohne GitHub-Token
abgerufen; vor der Freigabe muss der konfigurierte stabile Download-Endpunkt
öffentlich erreichbar sein. Bei öffentlichem Quellrepo ist kein zweites
Repository erforderlich. Erst nach Abnahme den Entwurf manuell veröffentlichen
und als neuestes stabiles Release markieren.
