# Claude Code verbinden

Melde dich als derselbe Betriebssystembenutzer wie der Companion in deiner lokalen Claude-Code-CLI an. Eine Statusline, ein zweiter Login oder ein API-Key sind nicht nötig. Unterstützt wird die CLI-Reihe **2.1 ab 2.1.337** mit `claude.ai`-Anmeldung und dem Nur-Lese-Controlaufruf `get_usage`. Ältere oder nicht erkannte Versionen liefern keine Quote. Der Companion aktualisiert Claude selbst nicht.

Der Companion startet einen frischen CLI-Prozess ohne Modellprompt, Sitzungsspeicherung, Tools oder konfigurierte MCP-Server. Er sendet ausschließlich `initialize` und `get_usage` (`skip_behaviors: true`, keine Transkriptanalyse). Er vergleicht das antwortende Konto mit `claude auth status` vor und nach der Messung. Kontodaten dienen nur dem flüchtigen Vergleich, nicht der API, dem Display oder dem Log. Bei fehlender Übereinstimmung, fehlenden Fenstern oder einem Fehler erscheint keine Quote. Die Erkennung erfolgt bei der nächsten Abfrage, nicht in Echtzeit beim Login. Bei einer gültigen neuen Messung erscheinen die Werte wieder.

`rate_limits.five_hour` und `seven_day` enthalten den **verbrauchten** Anteil (`utilization`, 0–100) und den optionalen ISO-Reset. Das Display zeigt den verbleibenden Anteil und die Zeit bis zum Reset. Ein fehlendes Fenster ist nicht 0 %. Alte Statusline-Aufrufe bleiben als stumme Kompatibilitätseinstiege bestehen und beeinflussen keine Werte. Es werden weder alte Hook-Dateien noch Quoten aus vorigen Dienstsitzungen übernommen. Eigene Statuslines bleiben unangetastet.

Quelle: [Anthropics CLI-Referenz](https://code.claude.com/docs/en/cli-reference) und die experimentelle `SDKControlGetUsageRequest`/`SDKControlGetUsageResponse`-Schnittstelle im [offiziellen Agent SDK 0.3.337](https://www.npmjs.com/package/@anthropic-ai/claude-agent-sdk/v/0.3.337). Ein inkompatibles Antwortformat wird nicht geschätzt. Protokolltest mit echter CLI ohne Konto und Netzwerk; die Quoten- und Wechseltests verwenden synthetische Konten.

**Simulatorbeispiele (synthetische Daten):** [Claude](assets/companion/claude.png), [beide Fenster und Resets](assets/companion/claude-details.png), [Codex](assets/companion/codex.png).
