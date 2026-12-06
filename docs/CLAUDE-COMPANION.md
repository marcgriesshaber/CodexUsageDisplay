# Claude Code verbinden

1. Melde dich auf demselben Rechner und unter demselben Betriebssystembenutzer in Claude Code an wie der Begleitdienst. Die Erkennung verwendet ausschließlich `claude auth status`, nicht den Schlüsselbund oder Anmeldedateien. Installiert sein allein genügt nicht. Bei API-Key, Drittanbieter oder Gateway werden keine Abo-Kontingente angenommen. Bei Fehler oder Zeitüberschreitung gilt „unavailable“, nicht „ausgeloggt“.
2. Der installierte Einstiegspunkt lautet `node "<absoluter Home-Pfad>/.codex-meter-releases/statusline.cjs"`. Nutze ihn in deiner **Benutzer**-Statusline, nicht in der Konfiguration eines fremden Projekts. Der Einstieg bleibt bei Versionswechseln gleich. Ohne eigene Statusline ergänze *nur* diesen Schlüssel in deiner `~/.claude/settings.json`, ohne andere Einstellungen zu entfernen (Beispiel mit macOS-Pfad, auf Windows etwa `C:/Users/Marc`, Pfad anpassen):

   ```json
   { "statusLine": { "type": "command", "command": "node \"/Users/Marc/.codex-meter-releases/statusline.cjs\"" } }
   ```

   **Schon eine Statusline eingerichtet?** Lass ihren Befehl und ihre Ausgabe unverändert. Gib aus deinem eigenen Skript eine Kopie der schon eingelesenen JSON-Eingabe lokal an den Einstieg weiter. Beispielsweise nach `input=$(cat)` in einer Bash-Statusline:

   ```sh
   printf '%s' "$input" | node "$HOME/.codex-meter-releases/statusline.cjs" || :
   ```

   Oder nach `$inputJson = [Console]::In.ReadToEnd()` in einem PowerShell-Skript:

   ```powershell
   $inputJson | node "$HOME/.codex-meter-releases/statusline.cjs"
   ```

   Die Eingabe nicht nochmals von stdin lesen und nicht protokollieren. Der Helfer benötigt keine Netzwerkverbindung und schreibt standardmäßig keine Statuszeile. Zum Trennen entferne nur den hinzugefügten Aufruf.
3. Nutze eine interaktive Claude-Code-Sitzung. Nach einer Anbieterantwort kann die Statusline `rate_limits.five_hour` und/oder `seven_day` enthalten. Jeder `used_percentage` ist **verbrauchter** Anteil; das Display zeigt **verbleibende** Prozent und die Zeit bis `resets_at` (Unix-Sekunden), soweit verfügbar. Sind beide Anbieter aktiv, wähle am Display das Konto; Details zeigt das zweite Fenster. Ausschließlich ein Wochenfenster ist ebenfalls gültig.

Der Dienst liest **keine Token-Logs, Projektverläufe, Kosten oder Anmeldegeheimnisse**. Nur die beiden Kontingentfenster und ihr Beobachtungszeitpunkt werden lokal gespeichert. Das ist keine Hintergrund-Usage-API: ohne Statusline-Sample gibt es keine Zahlen. Identische Statusline-Neuzeichnungen verlängern die Frische nicht. Nach zehn Minuten ohne geänderte Beobachtung erscheint der Cache als veraltet, nach einem Reset entfällt das betreffende Fenster. Nach beobachteter Abmeldung verwirft der Dienst den Cache. Die Statusline benennt das Konto nicht: bei einem direkten Kontowechsel beende alte Sitzungen und warte auf einen neuen Messwert. Gateway-Spend-Limits sind Geldbeträge, keine Abo-Fenster.

Quellen: [Claude Code: Statusline](https://code.claude.com/docs/en/statusline), [CLI-Referenz](https://code.claude.com/docs/en/cli-reference).

**Simulatorbeispiele (synthetische Daten, kein Live-Konto):** [Claude – Übersicht](assets/companion/claude.png), [Claude – beide Zeitfenster und Resets](assets/companion/claude-details.png), [Codex – dasselbe Display](assets/companion/codex.png). Die Bilder stammen aus der produktiven LVGL-Oberfläche mit der HTTP-Antwort eines lokal gestarteten Test-Begleitdienstes.