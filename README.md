# Keimling

Ein Instrument, bei dem Musik wie eine Pflanze aus einem Samen wächst. Zwei DNA-Stränge arbeiten zusammen:

- **Harmonie-DNA (24 Gene):** Tonart, Skala, Akkorde, Rhythmus, Bass/Pad/Arpeggio. Daraus erzeugt die Akkord-Engine
  einen Loop von 1 bis 128 Takten, nur mit spielbaren Akkorden.
- **Klang-DNA (66 Gene):** der eingebaute Synthesizer (3 Oszillatoren, 2 Filter, 3 Hüllkurven, 2 LFOs, Effekte).

Ein **Keimling** (Slot) besteht aus beiden plus 5 Phasen (Keimen, Wachsen, Wuchern, Blühen, Welken). Keimling läuft als **VST3**
(Windows, macOS), **AU** (macOS) und **Standalone-App**.

## Bedienung

**Oben:** Name, ‹ › blättert durch die Vorlagen, **Keimlinge** bzw. **Klänge** öffnet die Bibliothek (Werk und Eigene),
Speichern, Rückgängig/Wiederholen. „Mehr“ enthält Kopieren, Zurücksetzen, UUID und Pitchbend-Bereich.

**Ansicht „Akkorde“**
- **Tonart, Skala, Folge** direkt wählen. „Frei“ lässt die DNA die Folge bestimmen, sonst gibt es 40 fertige Folgen, nach Stil gruppiert (Pop, Jazz, Kanon, Blues ...).
- **Klick auf einen Akkord** zeigt alle spielbaren Akkorde der Tonart, oben die, die am besten zu den Nachbarn passen.
  Anhören, austauschen, neu würfeln oder festhalten. Festgehaltene Akkorde bleiben bei **Neue Variation** stehen.
- **Takte** von 1 bis 128. Unter den Akkorden stehen die Noten von Bass, Pad und Arpeggio.
- **M und S** schalten Bass, Pad und Arpeggio stumm oder solo. Klick auf den Namen spielt nur diesen Teil.
- **Auf einer Spur im Arrangement** zeigt die Ansicht die Noten der Spur. Von Hand geänderte Takte sind blau und
  bleiben bei neuen Akkorden stehen. **In die Spur** schreibt den ganzen Satz neu, auch über diese Takte.
- **KI (freiwillig):** Unter **Mehr, KI** einen eigenen OpenRouter-Schlüssel eintragen. Dann fragen **Neue Variation** und
  **Gene würfeln** ein Sprachmodell nach drei Vorschlägen. Keimling prüft sie mit festen Regeln, Jev bewertet die Harmonie,
  der beste wird ein Schritt für Rückgängig. Ohne Schlüssel, ohne Internet oder ohne brauchbaren Vorschlag würfelt Keimling selbst.
- **Neue Variation** würfelt oft und nimmt das Beste: Tauschakkorde, Phrasen über alle Takte, neue Muster und
  Übergänge. Die gewählte Folge bleibt erkennbar.
- **Rechtsklick auf Neue Variation** öffnet die Einstellungen dazu, jede Auswahl spielt sofort:
  **Akkordwechsel** auf 1/2, 1/4, 1/8 oder 1/16 im Takt (der Grundakkord auf der Eins bleibt, Bass, Pad und Arpeggio folgen),
  **Wie oft**, **Quantisieren** von Aus bis 1/128 (gerade, triolisch, punktiert) und **Vorlagen** für EDM, Elektronisch, Trance,
  House, Techno und mehr. Eigene Vorlagen speichern, laden und löschen. Mit KI-Schlüssel schreibt auch die KI Wechsel, Jev prüft sie.
- **Dichte 100 %** spielt Bass, Pad und Arpeggio in jedem Takt. Ab 50 % ist die Harmonie in jedem Takt zu hören.
- **MIDI-Datei** schreibt einen Durchlauf mit drei Spuren nach `Dokumente/Keimling/MIDI`.
- **Ansicht** 4, 8, 16, 32 oder Alle zeigt so viele Takte, ohne den Loop („Takte“) zu ändern. Strg und Mausrad zoomt.
- **Spuren**: „+ Spur“ nimmt Harmonie, Melodie, ein zweites Arpeggio und Schlagzeug (Kick, Hi-Hat, Shaker, Clap) dazu. Jede Spur kann einer Sequenz folgen, „Züchten“ macht eine neue. Rechtsklick auf eine Spur stellt sie ein.
- **Markieren** mit Klick, Strg, Umschalt oder Rahmen, **ändern** mit Rechtsklick. Doppelklick öffnet das **Node-Fenster** für den Takt:
  Akkorde und Noten von Hand, mit Beispielen oder KI, „Vorhören“ zusammen mit den Nachbartakten.
- Nach neuen Akkorden fragt Keimling, ob sie in diesem Keimling, als Kopie oder später gesichert werden.
- **Phasen** Keimen, Wachsen, Wuchern, Blühen, Welken mit eigenen Einstellungen (Rechtsklick), auch welche Spuren darin spielen. „Phasen würfeln“ mischt die Reihenfolge. Automatisch folgen sie der Songposition:
  Ein Takt im Song hat immer dieselbe Phase. Der Punkt zeigt die spielende Phase, der Reiter die bearbeitete.
- **Harmonie, Bass, Pad, Arpeggio, Ausdruck** sind die 24 Harmonie-Gene als Regler, **DNA** zeigt sie als Strang.
  Bass, Pad und Arpeggio können aus der DNA gewachsene Klänge oder Werks-Klänge haben, sonst spielen sie den Klang des Keimlings.

**Ansicht „Pflanze“** (öffnet zuerst: Samen, Äste und Klang-DNA des aktiven Slots)
- **Garten:** Vom Samen nach außen ziehen. Jeder der 7 Äste verändert das Erbgut in eine eigene Richtung.
  Doppelklick oder **Hier pflanzen** macht die Stelle zum neuen Samen.
- **Bass, Pad, Arpeggio** sind Punkte im Garten. Auf einen Ast gezogen, klingt die Ebene wie diese Stelle.
  Die Tabelle daneben zeigt Klang, Tiefe am Ast und Pegel. **Ebenen verteilen** würfelt die Äste.
- **Neue Klänge** züchtet Bass, Pad und Arpeggio neu aus der DNA. Die Noten bleiben, und jedes Gen der DNA bewegt alle drei.
- **KI hört zu** (mit OpenRouter-Schlüssel): Keimling schickt sechs Sekunden Klang samt Messwerten an Qwen. Jev prüft die
  Analyse, dann wachsen neue Klänge. **Analyse** zeigt, was die KI gehört hat. Rückgängig ist ein Schritt.
- **Akkordzeile:** Klick wechselt einen Akkord, **Neue Variation** würfelt neu.
- **Erbgut:** 66 Gene in 5 Gruppen. Balken ziehen ändert den Wert, Doppelklick setzt den Grundwert,
  Klick auf das Kürzel sperrt ein Gen gegen Mutation.

**Lied auf den Ästen**
- **Lied laden** (oben links im Garten): WAV, MP3, FLAC, AIFF oder OGG bis 5 Minuten. Keimling trennt Bass, Akkorde, Pads, Lead
  und Stimme, schneidet Schnipsel daraus und setzt sie auf die 7 Äste. Kick und Schlagzeug bleiben draußen. Tonart und Tempo kommen vom Lied.
- Alles rechnet auf dem eigenen Computer, nichts wird hochgeladen. Beim ersten Lied lädt Keimling einmalig rund 440 MB. Die
  Trennung braucht je Lied einige Minuten und rund 2,5 GB freien Arbeitsspeicher.
- **Raute am Ast ziehen:** innen „neu gewachsen“ (der Schnipsel in neuen Noten), außen „100 % gekreuzt“ (er bewegt sich und
  spielt im Rhythmus eines anderen Instruments aus dem Lied). **Neue Äste** würfelt, wer mit wem gekreuzt wird.
- **Rechtsklick auf einen Ast** zeigt alle Schnipsel, sortiert nach Instrument: anhören, auswählen, Kreuzung, Pegel, „Spielt mit“
  und ob Bass, Pad oder Arpeggio mit diesem Schnipsel spielen.
- Die **Klang-DNA**, Makros und Zufallsklang verändern auch die Schnipsel. **Kreuzung** und **Äste** unten sind Host-Parameter.
- Schon getrennte Spuren alle zusammen auswählen. Die Dateinamen sagen, was sie sind (Bass, Chords, Pad, Lead, Vocals, Drums).
- Technik und offene Punkte: `docs/song-seed.md`.

**Immer sichtbar**
- **8 Makros:** Jeder Knopf bewegt mehrere Gene. Klick auf den Namen öffnet die Belegung. Dazu Dichte, Transponieren, Hall.
  Doppelklick setzt zurück, Umschalt zieht feiner.
- **8 Slots**, Abspielen (eigener Takt) und Tempo. In der DAW folgt Keimling dem Transport.
- **Tasten: Noten oder Akkorde.** Mit „Akkorde“ spielt eine Taste einen ganzen, passenden Akkord.

**Automation:** Alle Gene, Makros, Slot, Phase, Pegel, Dichte, Transponieren und Hall sind Host-Parameter.
Bewegungen in der Oberfläche schreibt die DAW mit. Regler wirken auch in klingenden Noten.

**MIDI:** Pitchbend, Modulationsrad (Vibrato), Aftertouch (Helligkeit), Haltepedal.
MIDI-Ausgang: Bass auf Kanal 1, Pad 2, Arpeggio 3, Tasten-Akkorde 4, Äste mit Lied 5 bis 11.

**Zwei Plugins:** `Keimling` ist die ganze App mit Arrangement. `Keimling Instrument` ist nur das Instrument,
zum Laden in Cubase oder jeder anderen DAW.

## Arrangement (in Keimling)

Keimling ist **eine App** (VST3, AU unter macOS, Standalone). Sie startet im Arrangement. Keimling selbst ist dort ein Instrument in einer Spur: Der kleine Knopf **e** am Spurkopf öffnet seine Ansicht (Akkorde, Phasen, Klang-DNA) als eigenes Fenster. Plan und Stand: `docs/studio-plan.md`.

**Keimling im Arrangement**
- Eine **Keimling-Spur** spielt im Takt des Arrangements (Play, Cycle, Tempo). Mehrere Keimling-Spuren sind möglich, jede mit eigenem Fenster. Neu anlegen: **+ Keimling** oder **+ Spur**.
- **MIDI-Eingang** (Inspektor links): Die Noten einer Keimling-Spur spielen eine andere Spur, zum Beispiel ein **VST3-Instrument** oder einen Synth. Mit Aufnahme landen sie als bearbeitbarer Clip im Arrangement.
- Die Parameter von Keimling (alle Gene, Makros, Slot, Phase, Mischung) sind Drehregler im Tab „Instrument“: lernbar und automatisierbar.

**Arrangement wie in Cubase**
- Bis zu **64 Spuren**: Keimling, Synth mit Presets, Drums oder **VST3-Instrument**.
- Zeitleiste mit Lineal und Cycle (oben im Lineal ziehen, unten Position setzen), Raster, Marker (Einfg), MIDI-Import und -Export.
- Zoom wie in Cubase, im Arrangement und im Key-Editor getrennt: G/H, Umschalt+G/H, Strg+Mausrad, Lupe, Umschalt+F (alles), Alt+S (Auswahl), Alt+Z (zurück).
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
- **Mixer** (F3) mit Fader, Pan, Mute/Solo, Pegel und Sends auf FX A (Hall) und FX B (Delay), dazu Master mit Limiter. Er lässt sich auch unten andocken (Reiter **Mixer**).
- **Gruppen**: Spurköpfe mit Strg wählen, Rechtsklick, „Neue Gruppe“. Oder bei jeder Spur den **Ausgang** wählen (Inspektor, Mixer, Spurmenü).
- **FX-Kanäle**: „+ Send“ bei einer Spur legt einen Kanal mit einem Effekt an, den viele Spuren gemeinsam nutzen.
- **Sidechain**: Im Kompressor unter „Sidechain, hört auf“ eine andere Spur wählen, zum Beispiel die Drums, die den Bass drücken.
- **Einfrieren** (Spurmenü ⋯): Die Spur wird zur Audiodatei, ihr Plugin wird entladen. Das spart Rechenzeit und Speicher. Nur während des Einfrierens ist das Plugin zweimal geladen. Gibt es in der App, nicht im Plugin (dort friert die DAW ein).

**MIDI**
- Noten spielen die gewählte Spur oder Spuren mit festem MIDI-Kanal.
- Programmwechsel wählt Presets, Start/Stop/Continue steuert den Transport, CC 64 ist Haltepedal.
- Jeder Regler und Fader: Rechtsklick → *MIDI lernen*. Transport und Spurwahl lassen sich ebenfalls lernen.
- **16 Makros** stehen der DAW zur Automation zur Verfügung.
- In der App sind MIDI-Eingänge automatisch an; abschalten unter **Audio und MIDI** (oben rechts).

**Audiogerät (nur in der App)**
- Oben stehen Treiber, Puffer, Latenz (Ein- und Ausgang zusammen), CPU und Aussetzer. Ab 5 ms wird die Anzeige gelb, der Hinweis beim Darüberfahren sagt, was hilft. Ein Klick öffnet **Audio und MIDI**.
- Unter Windows nutzt Keimling **ASIO** mit Ein- und Ausgängen. Beim ersten Start sucht es den ASIO-Treiber deines Audiogeräts und stellt 64 Samples ein. **Niedrigste Latenz einstellen** macht das jederzeit neu. macOS nutzt CoreAudio.
- Viele Treiber (z. B. Steinberg UR) geben den Puffer selbst vor. Dann im Fenster **Audio und MIDI** auf **Treiber-Einstellungen …** klicken, 64 oder 32 Samples und den Modus „Low Latency“ wählen. Keimling übernimmt das sofort.
- Die Zeile oben zeigt Aussetzer der letzten Minute mit der Ursache, zum Beispiel „Aussetzer 12/min (Treiber/USB)“. Die Summe seit dem Start steht im Hinweis beim Darüberfahren.
- Aussetzer beim Laden oder Öffnen eines Plugins werden getrennt gezählt. Bei den übrigen nennt **Audio und MIDI** die Ursache: Rechenzeit der Spuren, Unterbrechung durch das System oder nur vom Treiber gemeldet (oft USB), dazu einen Vorschlag.
- Knackst es, den Puffer eine Stufe größer stellen (128 statt 64).
- **+ Audio** legt eine Spur mit einem Eingang des Audiogeräts an. **Mithören** schickt ihn live durch Inserts, Sends und Mixer.

**Audio aufnehmen und importieren**
- Aufnehmen: Spur mit **●** scharf schalten, oben **●** drücken. Der Clip wird um die Latenz des Audiogeräts verschoben und liegt genau auf dem Takt. Im Cycle entsteht pro Durchgang ein Take; Rechtsklick auf den Clip wechselt den Take.
- Importieren: Dateien ins Arrangement ziehen, **+ Audio** oder Rechtsklick (WAV, AIFF, FLAC, OGG; MP3 und M4A unter Windows und macOS über das System).
- Clip auswählen: Griffe oben blenden ein und aus, die Linie ändert die Lautstärke. Schere, Kleber, Kopieren und Undo gehen wie bei MIDI.
- Lange Dateien werden beim Abspielen von der Festplatte geladen und belegen nur wenige MB. Audio behält bei Tempowechsel sein Tempo.
- Alle Aufnahmen und Importe liegen in `%APPDATA%\Keimling\Audio` (macOS: `~/Library/Keimling/Audio`). Projekte verweisen darauf: beim Weitergeben den Ordner mitgeben. Gelöschte Clips lassen ihre Datei dort liegen.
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
| Windows, macOS | `Keimling Instrument.vst3` | wie `Keimling.vst3` |
| macOS | `Keimling Instrument.component` | `~/Library/Audio/Plug-Ins/Components/` |
| macOS | `Keimling.component` | `~/Library/Audio/Plug-Ins/Components/` |

Die macOS-Builds sind nur ad-hoc signiert. Vor dem ersten Start einmal im Terminal ausführen:
`xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/VST3/Keimling.vst3`

Unter Windows nutzt die Oberfläche WebView2. Das ist in Windows 10 und 11 normalerweise schon installiert.

## Selbst bauen

Engine und Tests (C++17, ohne Abhängigkeiten):

    cmake -S . -B build && cmake --build build && ctest --test-dir build

Plugin (C++20, JUCE 8 wird automatisch geladen; Windows braucht das WebView2-SDK, siehe `.github/workflows/build.yml`):

    cmake -S . -B build -DKEIMLING_BUILD_PLUGIN=ON -DCMAKE_BUILD_TYPE=Release
    cmake --build build --config Release --target Keimling_VST3 Keimling_Standalone KeimlingInstrument_VST3

## Aufbau

| Pfad | Inhalt |
|---|---|
| `include/keimling/ChordEngine.h`, `Arranger.h`, `Bridge.h` | Akkord-Engine: nur spielbare Akkorde, Loop 1–128 Takte |
| `include/keimling/seed/` | Keimling-Samen: 5 Phasen, Grundwerte, 8 Slots, UUID-Speicher |
| `include/keimling/Sequencer.h` | Samen → Notenliste, Loop-Wiedergabe im Echtzeit-Thread |
| `plugin/Source/Genes.*`, `Synth.*` | Klang-DNA und Klangerzeugung |
| `plugin/Source/SoundSeed.*` | Klang-Samen, Äste, Undo/Redo, Klang-Bibliothek |
| `plugin/Source/PluginProcessor.*` | Instrument: Takt, Ebenen, Slots, Parameter |
| `plugin/Source/Commands.cpp` | Befehle der Oberfläche |
| `plugin/Source/Params.*`, `Factory.*` | Host-Parameter, Werks-Keimlinge |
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

Notenerkennung: Basic Pitch von Spotify (Apache 2.0, liegt bei). Beim ersten Lied lädt Keimling OpenVINO (Apache 2.0) und das
Trennmodell BS-RoFormer SW nach. Dessen Seite nennt MIT, die Herkunft der Gewichte ist dort nicht belegt. Vor einem Verkauf klären.
