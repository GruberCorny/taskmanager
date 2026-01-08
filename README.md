# Task Manager

Ein einfacher Terminal-basierter Task Manager für macOS, geschrieben in C mit ncurses.

# Funktionen

- Prozessanzeige mit PID, Benutzer, Name, Status, Speicher und CPU-Auslastung
- Systemübersicht (CPU-Anzahl, Speicherverbrauch)
- Automatische Aktualisierung jede Sekunde
- Command-basierte Steuerung
- Sortierung nach CPU oder Speicher
- Prozesssuche
- Prozesse beenden
- Scrollbare Prozessliste


# Befehle

Alle Befehle sind case-insensitive (Groß-/Kleinschreibung spielt keine Rolle).

- `quit` oder `q` - Programm beenden
- `sort cpu` - Nach CPU-Auslastung sortieren
- `sort mem` - Nach Speicherverbrauch sortieren
- `kill <pid>` - Prozess mit angegebener PID beenden
- `search <name>` - Nach Prozessname suchen
- `refresh` - Prozessliste manuell aktualisieren
- `help` - Befehlsübersicht anzeigen

# Tastenkombinationen

- `UP/DOWN` - Durch die Prozessliste scrollen
- `ENTER` - Befehl ausführen


# Hinweise

Prozesse mit hoher Auslastung (CPU > 50% oder Speicher > 500MB) werden rot hervorgehoben.
