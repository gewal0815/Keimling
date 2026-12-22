# Keimling: Arrangement-Plan

Ziel: ein Arrangement wie in Cubase, als **VST3, AU und Standalone**, vollständig per **MIDI** steuer- und spielbar,
mit eigenen Effekten, Drehreglern, VST3-Plugins, Sound-Presets und Projekten zum Speichern und Laden.

**Eine App**: Keimling (Akkord-Engine, Phasen, Klang-DNA) und das Arrangement sind ein Plugin/Programm.
Oben umschalten zwischen *Keimling* und *Arrangement*. Keimling läuft als Spur im Arrangement.

## Bausteine

| Baustein | Inhalt | Stand |
|---|---|---|
| Klang | 66 Gene: neu Filter-Steilheit 12/24 dB, Analog-Drift, Anschlag → Filter | ✅ umgesetzt |
| Sound-Presets | Werks-Presets in 9 Kategorien, Programmwechsel per MIDI | ✅ umgesetzt |
| Effekte | 12 eingebaute Effekte mit Drehreglern: EQ, Kompressor, Gate, Sättigung, Chorus, Phaser, Delay (Tempo-Sync), Hall, Filter, Bitcrusher, Stereobreite, Limiter | ✅ umgesetzt |
| Drums | eingebautes Schlagzeug (Kick, Snare, Clap, Hi-Hats, Toms, Rimshot, Becken) auf GM-Noten | ✅ umgesetzt |
| Spuren | bis 64 Spuren; Instrument: Keimling-Synth, Drums oder VST3-Instrument | ✅ umgesetzt |
| Arrangement | Zeitleiste mit Lineal, Cycle (L/R-Locator), Raster, Clips: zeichnen, verschieben, kopieren, Länge, teilen, löschen, duplizieren | ✅ umgesetzt |
| Key-Editor | Piano-Roll für Clips: Noten zeichnen, verschieben, Länge, löschen, Velocity, Quantisieren | ✅ umgesetzt |
| Mixer (Overlay) | pro Kanal: Fader, Pan, Mute/Solo, Pegelanzeige, 8 Inserts, 2 Sends (FX-Kanal A Hall, B Delay); Master mit Inserts | ✅ umgesetzt |
| VST3-Host | Plugin-Suche, VST3-Instrumente und -Effekte in Spuren und Inserts, Plugin-Fenster, Zustand im Projekt | ✅ umgesetzt |
| MIDI | Noten auf gewählte Spur oder per Kanal, Aufnahme in Clips, MIDI-Lernen für jeden Regler, Programmwechsel, Start/Stop/Continue, 16 Makros für die DAW-Automation | ✅ umgesetzt |
| Projekte | Speichern/Laden als `<uuid>.json`, Export/Import, Zustand im DAW-Projekt | ✅ umgesetzt |
| Akkord-Generator | Harmonie-Samen (24 Gene, 3 Phasen) schreibt Bass-, Pad- und Arpeggio-Clips ins Arrangement | ✅ umgesetzt |
| Keimling-Spuren | Keimling im Takt des Arrangements, MIDI-Quelle für andere Spuren/VST3s, Parameter als Regler | ✅ umgesetzt |
| Aufnahme | Noten, Controller, Pitchbend, Aftertouch und alle Reglerbewegungen (Automation) | ✅ umgesetzt |
| Export | Cycle-Bereich als WAV (24 Bit) | ✅ umgesetzt |
| Später | Audio-Spuren, Automation direkt in der Zeitleiste zeichnen, Tempo-Spur, Taktarten außer 4/4, MIDI-Export, Undo für das Arrangement über 50 Schritte, Audio-Export | geplant |

## Technik

- **Modell** (Message-Thread): `Project` mit Spuren, Clips, Mixer, Inserts, MIDI-Zuordnungen. JSON mit Versionsnummer.
- **Audio-Thread**: `Engine` spielt Clips im Takt (DAW-Transport oder eigener Takt), verteilt MIDI, rechnet Instrumente,
  Inserts, Sends und Master. Er nimmt keine Sperre und fordert keinen Speicher an. Strukturänderungen (Spur hinzufügen,
  Plugin laden) baut der Message-Thread als neuen `Graph` und setzt ihn mit `Engine::publish` in einem Schritt ein.
  Altes wird erst freigegeben, wenn der Audio-Thread es nicht mehr benutzt. Reglerwerte sind atomar.
- **Mehrere Kerne**: `RtPool` verteilt die Spuren eines Blocks (nur in der App; im Plugin verteilt die DAW).
- **Audiogerät**: `AudioApp` (ASIO, CoreAudio, Eingänge, Latenz, Aussetzer), Fenster in `StandaloneApp`.
- **Messen**: `-DKEIMLING_BUILD_BENCH=ON` baut `AudioBench [Block] [Sekunden] [Spuren] [Helfer]`.
- **MIDI-Lernen**: jedes Ziel hat eine Adresse wie `t3.vol`, `t3.fx1.p2`, `t3.gene.f1c`, `master.vol`, `transport.play`.
  CC-Werte gehen über eine lock-freie Warteschlange vom Audio-Thread an das Modell.
- **Oberfläche**: Web-Oberfläche (JUCE WebView). Große Antworten werden in Teile zerlegt, weil manche Web-Views
  große Nachrichten nicht zuverlässig zustellen.
- **Tests**: Engine-Test ohne Oberfläche (Projekt bauen, rendern, speichern/laden, MIDI-Lernen), pluginval in der CI.

## Geprüft

- `plugin/tests/StudioTest.cpp`: Presets (hörbar, ohne Clipping), alle Effekte stabil, Wiedergabe, Cycle, Undo/Redo,
  8 Inserts, MIDI-Lernen, Programmwechsel, Aufnahme, Akkord-Generator, Projekt speichern/laden/DAW-Zustand und
  **Hosting eines echten VST3** (das Keimling-Instrument) mit gespeichertem Plugin-Zustand.
- pluginval Stufe 8 für die App (Linux lokal, Windows in der CI; macOS auf Wunsch).
- Oberfläche in der Standalone-App: Arrangement, Key-Editor, Instrument-Regler, Inserts, Mixer, Akkorde, MIDI, Projekte.

## Offen

- Klang nur technisch geprüft (Pegel, Helligkeit), nicht gehört.
- Plugin-Fenster fremder VST3 in der DAW (Plugin im Plugin) ist nur unter Linux ohne Bildschirm getestet.
- Audio-Spuren, Automationsspuren, Tempo-Spur, andere Taktarten, Audio-Export.
