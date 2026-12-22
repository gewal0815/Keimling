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

## Arrangement (in Keimling)

Keimling ist **eine App** (VST3, AU unter macOS, Standalone). Sie startet im Arrangement. Keimling selbst ist dort ein Instrument in einer Spur: Der kleine Knopf **e** am Spurkopf öffnet seine Ansicht (Akkorde, Phasen, Klang-DNA) als eigenes Fenster. Plan und Stand: `docs/studio-plan.md`.

**Keimling im Arrangement**
- Eine **Keimling-Spur** spielt im Takt des Arrangements (Play, Cycle, Tempo). Mehrere Keimling-Spuren sind möglich, jede mit eigenem Fenster. Neu anlegen: **+ Keimling** oder **+ Spur**.
- **MIDI-Eingang** (Inspektor links): Die Noten einer Keimling-Spur spielen eine andere Spur, zum Beispiel ein **VST3-Instrument** oder einen Synth. Mit Aufnahme landen sie als bearbeitbarer Clip im Arrangement.
- Die Parameter von Keimling (Ast, Wachstum, Tempo, Slot, Mischung) sind Drehregler im Tab „Instrument“: lernbar und automatisierbar.

**Arrangement wie in Cubase**
- Bis zu **64 Spuren**: Keimling, Synth mit Presets, Drums oder **VST3-Instrument**.
- Zeitleiste mit Lineal und Cycle (oben im Lineal ziehen, unten Position setzen), Raster, Zoom (Strg+Mausrad).
- **e** steht an jeder Spur, jedem VST und jedem Insert (Spurkopf, Inspektor, Mixer), öffnet die Ansicht und leuchtet, solange sie offen ist.
- **+ Spur** (T): alle Instrumente in einer Liste mit Suche. Das Instrument einer Spur lässt sich später wechseln, die Clips bleiben.
- **Inspektor** links: Instrument, Pegel, Pan, Inserts, Sends und MIDI-Eingang der gewählten Spur.
- Werkzeuge: Auswahl, Schere, Kleber, Radierer, Stumm, Stift (Tasten 1, 3, 4, 5, 7, 8 wie in Cubase). **?** zeigt alle Tastenbefehle.
- Mehrere Clips auswählen (Rahmen, Umschalt+Klick, Strg+A), verschieben, mit Alt kopieren, an beiden Rändern kürzen, Strg+C/V, Strg+D, Strg+K.
- **Automation:** **A** am Spurkopf klappt Automationsspuren auf. Klick setzt Punkte, der Stift zeichnet frei, **+** wählt weitere Parameter. **W** oben schreibt Reglerbewegungen beim Abspielen mit.
- Ein Doppelklick auf einen Clip öffnet den **Key-Editor**: Noten, Anschlag, Quantisieren.
- **Undo/Redo** für alles (Strg+Z / Strg+Y, 100 Schritte).

**Aufnahme (●, Num * oder Strg+R): nimmt alles auf**
- **Noten** von MIDI-Eingang, Bildschirmklaviatur und MIDI-Quelle (z. B. Keimling) auf aufnahmebereiten Spuren.
- **Controller, Pitchbend und Aftertouch** in den Clip. Sie werden beim Abspielen wieder gesendet, an VST3s komplett.
- **Reglerbewegungen als Automation**, egal ob per Maus, MIDI-Controller (MIDI-Lernen) oder DAW-Makro. Das gilt für Lautstärke, Pan, Sends, Klang-Gene, Effekte sowie Plugin- und Keimling-Parameter. Die Kurven lassen sich in den Automationsspuren bearbeiten. Die Liste im Tab „MIDI“ kann eine Kurve aus- oder einschalten und löschen.

**VST3-Plugins**
- **Plugins** öffnet die Liste. Beim ersten Öffnen startet die Suche automatisch in den üblichen VST3-Ordnern. Ein Plugin, das beim Suchen abstürzt, wird beim nächsten Mal übersprungen.
- Instrumente als Spur, Effekte als Insert. **e** öffnet das **Plugin-Fenster**.
- Alle **Plugin-Parameter als Drehregler** (Tab „Instrument“, bei Inserts „Parameter“): lernbar und automatisierbar.
- Der Plugin-Zustand wird im Projekt gespeichert.

**Klang und Effekte**
- Synth-Spuren: **66 Gene als Drehregler**, **36 Werks-Presets** in 8 Kategorien.
- Neu im Klang: Filter mit 24 dB, Analog-Drift, Anschlag → Filter.
- **8 Inserts pro Spur** mit 12 eingebauten Effekten oder VST3-Effekten.
- **Mixer** (F3) mit Fader, Pan, Mute/Solo, Pegel und Sends auf FX A (Hall) und FX B (Delay), dazu Master mit Limiter.

**MIDI**
- Noten spielen die gewählte Spur oder Spuren mit festem MIDI-Kanal.
- Programmwechsel wählt Presets, Start/Stop/Continue steuert den Transport, CC 64 ist Haltepedal.
- Jeder Regler und Fader: Rechtsklick → *MIDI lernen*. Transport und Spurwahl lassen sich ebenfalls lernen.
- **16 Makros** stehen der DAW zur Automation zur Verfügung.
- In der App sind MIDI-Eingänge automatisch an; abschalten unter **Audio und MIDI** (oben rechts).

**Audiogerät (nur in der App)**
- Oben rechts stehen Treiber, Latenz, CPU und Aussetzer. Ein Klick öffnet **Audio und MIDI**.
- Unter Windows nutzt Keimling **ASIO** mit Ein- und Ausgängen. Beim ersten Start sucht es den ASIO-Treiber deines Audiogeräts und stellt 64 Samples ein. **Niedrigste Latenz einstellen** macht das jederzeit neu. macOS nutzt CoreAudio.
- Knackst es, den Puffer eine Stufe größer stellen (128 statt 64).
- **+ Audio** legt eine Spur mit einem Eingang des Audiogeräts an. **Mithören** schickt ihn live durch Inserts, Sends und Mixer. Aufnehmen von Audio gibt es noch nicht.
- Spuren und VST3s rechnen auf mehreren Kernen. Eingebaute Klänge, die ausgeklungen sind, kosten keine Rechenzeit.

**Akkorde**: Der Tab „Akkorde“ schreibt spielbare Akkorde in Tonart und Skala als Bass-, Akkord- und Arpeggio-Clips (1–128 Takte).

**Export WAV**: Der Cycle-Bereich wird abgespielt und als 24-Bit-WAV gespeichert, inklusive Ausklang von Hall und Delay. Danach zeigt „WAV im Ordner zeigen“ die Datei.

**Projekte**: Speichern als `<uuid>.json`, Laden aus der Liste, Export und Import als JSON (mit Keimling- und Plugin-Zuständen). In der DAW steckt alles im DAW-Projekt. Ein Projekt aus einer älteren Keimling-Version öffnet sich als Keimling-Spur.

| | Projekte | Exporte | Plugin-Liste |
|---|---|---|---|
| Windows | `%APPDATA%\Keimling\Projekte` | `Dokumente\Keimling\Exporte` | `%APPDATA%\Keimling\Studio\plugins.xml` |
| macOS | `~/Library/Keimling/Projekte` | `~/Documents/Keimling/Exporte` | `~/Library/Keimling/Studio/plugins.xml` |

## Ordner

| | Keimlinge | Klänge |
|---|---|---|
| Windows | `%APPDATA%\Keimling\Seeds` | `%APPDATA%\Keimling\Klaenge` |
| macOS | `~/Library/Application Support/Keimling/Seeds` | `~/Library/Keimling/Klaenge` |

## Installation

Fertige Builds liegen nach jedem Push unter **Actions → Build → Artifacts**.

| System | Datei | Zielordner |
|---|---|---|
| Windows | `Keimling.vst3` | `C:\Program Files\Common Files\VST3\` |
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
| `plugin/Source/studio/` | App und Arrangement: Projekt, Engine, Effekte, Drums, VST3-Host, Prozessor, Editor |
| `plugin/ui/studio.html` | Oberfläche des Arrangements |
| `tests/`, `plugin/tests/` | Tests |
| `docs/` | Details und offene Annahmen |
| `prototype/` | ursprünglicher Browser-Prototyp |

## Lizenz

JUCE steht unter AGPLv3 oder einer kommerziellen Lizenz. Als Open Source unter AGPLv3 ist das in Ordnung.
Für einen geschlossenen oder kostenpflichtigen Vertrieb braucht es eine kommerzielle JUCE-Lizenz.

**ASIO** (Windows-App): Die ASIO-Header von Steinberg liegen JUCE bei und stehen wahlweise unter GPLv3 oder dem Steinberg-ASIO-Vertrag.
Als Open Source unter (A)GPLv3 ist das in Ordnung. Für einen geschlossenen Vertrieb muss vorher der ASIO-Lizenzvertrag mit Steinberg
unterschrieben sein. ASIO ist eine Marke der Steinberg Media Technologies GmbH.
