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

## Bedienung wie in Cubase: Stufenplan

Ziel: Wer Cubase kennt, findet sich ohne Anleitung zurecht. Keimling ist dabei ein Instrument **in** der Spur, nicht ein zweiter Bereich der App.

| Stufe | Inhalt | Stand |
|---|---|---|
| 1. Ansichten und Handhabung | **e-Knopf** an jeder Spur, jedem VST und jedem Insert (Spurkopf, Inspektor, Mixer), leuchtet, solange die Ansicht offen ist · Keimling öffnet als eigenes Fenster neben dem Arrangement · ein Dialog **+ Spur** mit Suche, Keimling steht oben · **Inspektor** (Instrument, Kanal, Inserts, Sends, MIDI) · Instrument einer Spur wechseln, ohne Clips zu verlieren · Spurhöhe, Spuren am Kopf umsortieren, Pegel im Spurkopf · Bildlaufleiste, Autoscroll | ✅ umgesetzt |
| 1. Clips | mehrere auswählen (Rahmen, Umschalt, Strg+A), gemeinsam verschieben, kopieren, einfügen, wiederholen; beide Ränder ziehen; Schere, Kleber, Stumm; jeweils ein Undo-Schritt · Tastenbefehle nach Cubase-Vorbild (Knopf **?** zeigt alle) | ✅ umgesetzt |
| 1. Automation | Automationsspuren unter jeder Spur für Kanal, Synth, Drums, Inserts, VST- und Keimling-Parameter; Punkte setzen, ziehen, frei zeichnen; **R** liest, **W** schreibt Reglerbewegungen beim Abspielen, auch aus den Fenstern von Keimling und VSTs | ✅ umgesetzt |
| 2. Audio-Spuren | WAV/AIFF/FLAC importieren, vom Interface aufnehmen, Clips mit Wellenform, Fades, Lautstärke je Clip · Takes beim Aufnehmen im Cycle | ✅ umgesetzt |
| 3. Mischen und Routing | **Ausgang** je Spur: Master oder eine **Gruppe**, Gruppen auch in Gruppen · beliebig viele **FX-Kanäle** neben Hall und Delay, jede Spur mit eigenem Send-Regler (bis 8) · **Sidechain** am Kompressor, auch von einer stummen Spur · Mixer im unteren Bereich andockbar · Spur **einfrieren** und auftauen | ✅ umgesetzt |
| 3a. Zoom | Arrangement und Key-Editor zoomen getrennt, in Breite und Höhe: **G/H**, **Umschalt+G/H**, Schieberegler, Bildlaufleisten, Strg+Mausrad (mit Umschalt: Höhe), im Lineal nach oben oder unten ziehen, Werkzeug **Lupe** · ganzes Projekt (**Umschalt+F**), Auswahl (**Alt+S**), gewählte Spur groß (**Z**), Zoom zurück (**Alt+Z**) · Ansicht wird im Projekt gespeichert | ✅ umgesetzt |
| 4. Marker und MIDI | Marker und Bereiche unter dem Lineal, Sprung mit Umschalt+N/B und Umschalt+1–9 · MIDI-Dateien importieren und exportieren | ✅ umgesetzt |
| 4. Komposition | Tempo-Spur, Taktarten außer 4/4, Akkordspur, die Keimling und andere Spuren steuert | geplant |
| 5. Ausgabe | Export einzelner Spuren (Stems), schneller als Echtzeit, FLAC | geplant |

## Technik

- **Modell** (Message-Thread): `Project` mit Spuren, Clips, Mixer, Inserts, MIDI-Zuordnungen. JSON mit Versionsnummer.
- **Audio-Thread**: `Engine` spielt Clips im Takt (DAW-Transport oder eigener Takt), verteilt MIDI, rechnet Instrumente,
  Inserts, Sends und Master. Er nimmt keine Sperre und fordert keinen Speicher an. Strukturänderungen (Spur hinzufügen,
  Plugin laden) baut der Message-Thread als neuen `Graph` und setzt ihn mit `Engine::publish` in einem Schritt ein.
  Altes wird erst freigegeben, wenn der Audio-Thread es nicht mehr benutzt. Reglerwerte sind atomar.
- **Routing**: `Graph::finish` ordnet die Spuren in Stufen (MIDI-Quellen, Spuren, Gruppen, FX-Kanäle, Sidechains); alles kommt im selben Block an.
  Verbindungen im Kreis lehnt die Oberfläche ab, in beschädigten Projekten werden sie gelöst.
- **Einfrieren**: `Freeze.cpp` rechnet die Spur mit einer eigenen Kopie der Plugins in eine Datei (32 Bit), während das Arrangement weiterläuft.
  Danach wird das Plugin entladen. Die Spur ist gesperrt, bis sie aufgetaut wird; ein neues Tempo taut sie auf.
- **Mehrere Kerne**: `RtPool` verteilt jede Stufe eines Blocks (nur in der App; im Plugin verteilt die DAW).
- **Audio-Clips**: `AudioPool` lädt im Hintergrund die nächsten Sekunden jeder Datei in Stücken und entlädt den Rest,
  importiert und schreibt Aufnahmen. Der Audio-Thread liest nur fertige Stücke (`AudioPlan` im Graph) und wartet nie.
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
- `tools/ui-test/studio-ui.test.cjs`: bedient die Oberfläche in Chromium mit Maus und Tastatur gegen das echte Backend
  (e-Knöpfe, Spur hinzufügen, Inspektor, Clips, Automation, Key-Editor, Mixer).

## Offen

- Sidechain gibt es am eingebauten Kompressor, noch nicht an fremden VST3-Kompressoren.
- Klang nur technisch geprüft (Pegel, Helligkeit), nicht gehört.
- Plugin-Fenster fremder VST3 in der DAW (Plugin im Plugin) ist nur unter Linux ohne Bildschirm getestet.
- Automation läuft im Takt der Oberfläche (60-mal pro Sekunde), noch nicht samplegenau.
- Leertaste und Tastenbefehle wirken nur, wenn das Hauptfenster vorn ist, nicht in Plugin-Fenstern.
