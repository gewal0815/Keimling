# Keimling

Ein Instrument, bei dem Musik wie eine Pflanze aus einem Samen wächst. Zwei DNA-Stränge arbeiten zusammen:

- **Harmonie-DNA (24 Gene):** Tonart, Skala, Akkorde, Rhythmus, Bass/Pad/Arpeggio. Daraus erzeugt die Akkord-Engine
  einen Loop von 1 bis 128 Takten, nur mit spielbaren Akkorden.
- **Klang-DNA (63 Gene):** der eingebaute Synthesizer (3 Oszillatoren, 2 Filter, 3 Hüllkurven, 2 LFOs, Effekte).

Ein **Keimling** (Slot) besteht aus beiden plus 3 Phasen (Keimen, Wachsen, Blühen). Keimling läuft als **VST3**
(Windows, macOS), **AU** (macOS) und **Standalone-App**.

## Bedienung

**Ansicht „Akkorde“**
- 8 Slots unten in der Transportleiste. Jeder neue Start beginnt mit Grundwerten.
- **Abspielen** startet den eigenen Takt (im Standalone nötig). In der DAW folgt Keimling dem Transport.
- Loop-Anzeige mit Akkorden und Abspielposition, **Takte (Loop)** von 1 bis 128.
- **Neue Variation** würfelt eine neue Anordnung mit denselben Genen, **Harmonie-Gene würfeln** setzt alle 24 Gene neu.
- **Phasen:** Keimen, Wachsen, Blühen. Jede Phase hat eigene Einstellungen (Länge, Dichte, Anschlag, Oktave,
  Swing, Mutation, Helligkeit, Komplexität) und wechselt automatisch nach ihrer Länge.
- **Mischung:** Lautstärke von Bass, Pad und Arpeggio im eingebauten Klang.
- **Speichern / Keimlinge:** Jeder Keimling hat eine **UUID** und wird als `<uuid>.json` gespeichert, mit Harmonie,
  Phasen und Klang. Laden per Liste oder UUID.
- **MIDI-Ausgang:** Bass auf Kanal 1, Pad auf 2, Arpeggio auf 3. So kann jedes andere Instrument die Noten spielen.

**Ansicht „Klang“** (Klang-DNA des aktiven Slots)
- **Garten:** Vom Samen nach außen ziehen. Jeder der 7 Äste verändert das Erbgut in eine eigene Richtung.
  Doppelklick oder **Hier pflanzen** macht die Stelle zum neuen Samen.
- **Erbgut:** 63 Gene in 5 Gruppen. Balken ziehen ändert den Wert, Doppelklick setzt den Grundwert,
  Klick auf das Kürzel sperrt ein Gen gegen Mutation.
- **Undo/Redo** (3 Stufen, bis 100 einstellbar), **Klang-Bibliothek** für reine Klänge.
- Klaviatur und MIDI-Eingang spielen live mit dem Pad-Klang.

## Keimling Studio (Arrangement, Mixer, Effekte, VST3-Host)

Zweites Plugin im selben Repo, als **VST3**, **AU** (macOS) und **Standalone**. Plan und Stand: `docs/studio-plan.md`.

**Arrangement wie in Cubase**
- Bis zu **64 Spuren**: Keimling-Synth, eingebaute Drums oder ein beliebiges **VST3-Instrument**.
- Zeitleiste mit Lineal und Cycle (im Lineal ziehen), Raster, Zoom (Strg+Mausrad).
- Werkzeuge: Auswahl, Stift, Radierer, Schere (Tasten 1–4).
- Clips verschieben, mit Alt kopieren, Länge am rechten Rand, teilen, duplizieren (Strg+D), stummschalten.
- Ein Doppelklick auf einen Clip öffnet den **Key-Editor**: Noten zeichnen, verschieben, Länge ändern, löschen, Anschlag, Quantisieren.
- **Undo/Redo** für alles (Strg+Z / Strg+Y, 100 Schritte).

**Klang und Effekte**
- Jede Synth-Spur hat **66 Gene als Drehregler** und **36 Werks-Presets** in 8 Kategorien (Bass, Lead, Pad, Keys, Pluck, Glocke, Blech, FX).
- Neu im Klang: Filter mit 24 dB, Analog-Drift, Anschlag → Filter.
- **8 Inserts pro Spur** mit 12 eingebauten Effekten (EQ, Kompressor, Gate, Sättigung, Chorus, Phaser, Delay mit Tempo-Sync, Hall, Filter, Bitcrusher, Stereo, Limiter) oder **VST3-Effekten**.
- **Mixer** (F3) mit Fader, Pan, Mute/Solo, Pegelanzeige, Sends auf FX A (Hall) und FX B (Delay) und Master mit Limiter.

**MIDI**
- Noten spielen die gewählte Spur oder Spuren mit festem MIDI-Kanal. Aufnahme in Clips (R).
- Programmwechsel wählt Presets, Start/Stop/Continue steuert den Transport, CC 64 ist Haltepedal.
- **Jeder Drehregler und Fader**: Rechtsklick → *MIDI lernen*, dann am Controller bewegen. Transport und Spurwahl lassen sich ebenfalls lernen.
- **16 Makros** erscheinen in der DAW als automatisierbare Parameter und können jedem Regler zugewiesen werden.

**Akkorde**: Der Akkord-Generator (Tab „Akkorde“) schreibt spielbare Akkorde in Tonart und Skala als Bass-, Akkord- und Arpeggio-Clips (1–128 Takte).

**Projekte**: Speichern als `<uuid>.json`, Laden aus der Liste, Export und Import als JSON. Plugin-Zustände sind enthalten. In der DAW wird das ganze Projekt im DAW-Projekt gespeichert.

| | Projekte | Plugin-Liste |
|---|---|---|
| Windows | `%APPDATA%\Keimling\Projekte` | `%APPDATA%\Keimling\Studio\plugins.xml` |
| macOS | `~/Library/Keimling/Projekte` | `~/Library/Keimling/Studio/plugins.xml` |

Plugins sucht **Plugins → Plugins suchen** in den üblichen VST3-Ordnern. Ein Plugin, das beim Suchen abstürzt, wird beim nächsten Mal übersprungen.

## Ordner

| | Keimlinge | Klänge |
|---|---|---|
| Windows | `%APPDATA%\Keimling\Seeds` | `%APPDATA%\Keimling\Klaenge` |
| macOS | `~/Library/Application Support/Keimling/Seeds` | `~/Library/Keimling/Klaenge` |

## Installation

Fertige Builds liegen nach jedem Push unter **Actions → Build → Artifacts**.

| System | Datei | Zielordner |
|---|---|---|
| Windows | `Keimling.vst3`, `Keimling Studio.vst3` | `C:\Program Files\Common Files\VST3\` |
| macOS | `Keimling.vst3` | `~/Library/Audio/Plug-Ins/VST3/` |
| macOS | `Keimling.component` | `~/Library/Audio/Plug-Ins/Components/` |

Die macOS-Builds sind nur ad-hoc signiert. Vor dem ersten Start einmal im Terminal ausführen:
`xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/VST3/Keimling.vst3`

Unter Windows nutzt die Oberfläche WebView2. Das ist in Windows 10 und 11 normalerweise schon installiert.

## Selbst bauen

Engine und Tests (C++17, ohne Abhängigkeiten):

    cmake -S . -B build && cmake --build build && ctest --test-dir build

Plugin (C++20, JUCE 8 wird automatisch geladen; Windows braucht das WebView2-SDK, siehe `.github/workflows/build.yml`):

    cmake -S . -B build -DKEIMLING_BUILD_PLUGIN=ON -DCMAKE_BUILD_TYPE=Release
    cmake --build build --config Release --target Keimling_VST3 Keimling_Standalone

## Aufbau

| Pfad | Inhalt |
|---|---|
| `include/keimling/ChordEngine.h`, `Arranger.h` | Akkord-Engine: nur spielbare Akkorde, Loop 1–128 Takte |
| `include/keimling/seed/` | Keimling-Samen: 3 Phasen, Grundwerte, 8 Slots, UUID-Speicher |
| `include/keimling/Sequencer.h` | Samen → Notenliste, Loop-Wiedergabe im Echtzeit-Thread |
| `plugin/Source/Genes.*`, `Synth.*` | Klang-DNA und Klangerzeugung |
| `plugin/Source/SoundSeed.*` | Klang-Samen, Äste, Undo/Redo, Klang-Bibliothek |
| `plugin/Source/PluginProcessor.*` | Plugin: Takt, drei Klang-Ebenen, MIDI-Ausgang, Befehle der Oberfläche |
| `plugin/ui/index.html` | Oberfläche (Akkorde + Klang) |
| `plugin/Source/Presets.*` | 36 Werks-Presets |
| `plugin/Source/studio/` | Keimling Studio: Projekt, Engine, Effekte, Drums, VST3-Host, Prozessor, Editor |
| `plugin/ui/studio.html` | Oberfläche von Keimling Studio |
| `tests/`, `plugin/tests/` | Tests |
| `docs/` | Details und offene Annahmen |
| `prototype/` | ursprünglicher Browser-Prototyp |

## Lizenz

JUCE steht unter AGPLv3 oder einer kommerziellen Lizenz. Als Open Source unter AGPLv3 ist das in Ordnung.
Für einen geschlossenen oder kostenpflichtigen Vertrieb braucht es eine kommerzielle JUCE-Lizenz.
