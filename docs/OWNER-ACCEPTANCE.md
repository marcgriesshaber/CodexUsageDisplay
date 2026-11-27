# Abnahme am eigenen Waveshare (noch nicht durchgeführt)

Nur für das ESP32-S3-Touch-AMOLED-2.16. Notiere Boardrevision, Build/Commit, Paketprofil und Ergebnis jedes Tests. Keine Zugangsdaten, Bildschirmfotos der Tastatureingabe, Rohantworten oder Speicherabbilder anhängen.

**Vor dem Anschließen:** Erst das Paket am PC ohne `--flash` prüfen. Die USB-Beta ist ein Host-Build; sie belegt weder Standalone-WLAN noch OTA. Das geschützte Paket setzt ein getrennt freigegebenes, passend provisioniertes Board und einen erprobten USB-Recovery-Weg voraus ([Provisionierung](PROVISIONING.md)). Weder einen anderen Installer noch einen erzwungenen Flash verwenden, wenn das Paket abgelehnt wird.

| Ablauf | Bestanden, wenn … |
|---|---|
| Erststart, Touch | Nach Trennen des Datenkabels startet das Gerät am USB-Netzteil. Alle Menüs sowie Zurück/Schließen sind auf dem echten Panel sichtbar und mit dem Finger zuverlässig bedienbar. |
| WLAN wechseln | Ein dediziertes 2,4-GHz-Testnetz verbinden; dann einen Wechsel mit absichtlich falschem Passwort versuchen. Das Gerät gibt verständliche Rückmeldung und behält das zuvor funktionierende Netz. Nach Neustart und nach Aus-/Einschalten des Access Points verbindet es sich erneut. |
| Anzeige | Helligkeit und Nachtmodus ändern, Gerät neu starten, gespeicherte Werte prüfen. Im Leerlauf Dimmung/Einbrennschutz beobachten; beim Aufwecken darf kein unbeabsichtigter Tastendruck eine Einstellung auslösen. |
| Werksreset | Zuerst abbrechen: Einstellungen und WLAN bleiben. Erneut öffnen, physisch bestätigen, Neustart abwarten: Einstellungen sind zurückgesetzt; das frühere Netz wird nicht automatisch verbunden. Es wird kein vollständiges Flash-Löschen verlangt. |
| Später: OTA mit Testschlüssel | Nur auf einem dafür vorbereiteten Testgerät und mit zwei zugehörigen Testversionen. Erst nach ausdrücklicher Installation darf ein Slotwechsel erfolgen. Verbindungsabbruch muss die alte Version startfähig lassen. Falsche Signatur, falsches Board und alte Version dürfen das Bootziel nicht ändern. |
| Später: Rollback/Recovery | Nur mit vorbereitetem Testimage, das beim Selbsttest kontrolliert scheitert, und gesichertem Recovery-Weg. Bootversion vor/nach dem Versuch dokumentieren; danach Wiederherstellung über den für das geschützte Board freigegebenen Weg prüfen. |
| **Gesperrt:** Live-Kontingent | Erst mit belegtem autorisierten Gerätezugang: Anzeige mit der zeitgleichen Kontoreferenz vergleichen, beide Fenster einzeln über den Reset verfolgen, Token-Erneuerung und erneute Anmeldung prüfen. Bis dahin keine Tokens importieren und den 24-h-Test nicht als bestanden markieren. |

Ein 24-h-Test zählt nur mit abgeschaltetem Begleit-PC, ohne Relay und mit tatsächlich aktualisierten Kontodaten. Ein über 24 Stunden sichtbares Simulatorbild oder ein zwischengespeicherter Wert reicht nicht aus.
