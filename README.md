# Tessera Smart Home Panel

Version 0.1.4 – kompakte Beleuchtungssteuerung.

Eine Kachel pro Raum, Bereich oder Etage. Mehrere Kacheln desselben Typs können unabhängig konfiguriert werden.

## Einrichtung
1. Plugin über Tessera hinzufügen (GitHub-Link oder lokaler Plugin-Ordner).
2. Kachel „Beleuchtung“ hinzufügen, beispielsweise „Beleuchtung EG“ nennen.
3. Bis zu zwölf Entitäten der Domains light oder switch auswählen. Nicht benötigte Felder leer lassen. Optional eigene kurze Anzeigenamen hinterlegen.
4. Eine zweite Kachel für das OG hinzufügen.
5. Tippen öffnet die eigene Karte mit automatisch paginierten Lichtschaltern. Tessera stellt den Zurück-Button bereit.

Gelbes gefülltes Symbol = AN, graues Kontursymbol = AUS; die Kachelfarben wechseln unabhängig vom Zustand zwischen Tessera-Grün und Mint/Petrol, „Nicht verfügbar“ = kein verlässlicher Zustand. Der Zustand ändert sich erst mit Rückmeldung aus Home Assistant. Während eines Schaltvorgangs zeigt die Karte „Warte auf HA“; bei ausbleibender Rückmeldung wird ein Fehler angezeigt. Doppelt eingetragene Entitäten werden nur einmal übernommen.

Nur explizit ausgewählte Licht- und Schalterentitäten sind steuerbar. Keine Sammelabschaltung in dieser Beta. Keine Cloud-Dienste, keine Änderungen am 3D-Drucker-Plugin. Heizregler und weitere Kategorien sind für spätere Versionen vorgesehen.

API 0.26, ESPHome ab 2026.6.2. Die Installation und auf dem realen Display verfügbare Fläche müssen im praktischen Test bestätigt werden.
