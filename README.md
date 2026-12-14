# Keimling

Ein Synthesizer, bei dem Klänge wie Pflanzen aus einem Samen wachsen. Er läuft als **VST3** (Windows, macOS), als **AU** (macOS) und als **Standalone-App**.

## Bedienung

- **Garten:** Vom Samen in der Mitte nach außen ziehen. Jeder der 7 Äste verändert das Erbgut in eine eigene Richtung, und je weiter außen, desto stärker. Ein Doppelklick oder **Hier pflanzen** macht die Stelle zum neuen Samen.
- **Erbgut:** 63 Gene in 5 Gruppen (Oszillatoren, Filter, Hüllkurven, Modulation, Raum & Ausgang).
  - Balken ziehen ändert den Wert.
  - Ein Doppelklick setzt ein Gen auf den Grundwert, die helle Linie zeigt ihn an.
  - Ein Klick auf das Kürzel sperrt ein Gen gegen Mutation.
- **Grundwerte:** Jeder neue Samen startet mit festen Grundwerten (Init-Patch). **Alles auf Grundwert** setzt das ganze Erbgut zurück.
- **Undo/Redo:** 3 Stufen als Standard, einstellbar bis 100 (Strg+Z, Strg+Y).
- **Samen-Bibliothek:** Jeder Samen hat eine **UUID** und wird als `<uuid>.json` gespeichert. Man kann ihn per UUID, aus der Liste oder als eingefügtes JSON laden.
  - Windows: `%APPDATA%\Keimling\Samen`
  - macOS: `~/Library/Keimling/Samen`
- **Automation in der DAW:** Die Parameter **Ast** (Samen, Ast 1–7) und **Wachstum** (0–100 %) lassen sich automatisieren. Neue Noten klingen dann mit dem Klang an dieser Stelle.

## Klangerzeugung

- 16 Stimmen
- 3 Oszillatoren mit stufenloser Welle (Sinus → Dreieck → Sägezahn → Rechteck), Unison bis 7 Stimmen, Sub-Oszillator, Rauschen mit Klangfarbe, FM
- 2 Filter (Tief-, Band-, Hochpass) mit Drive und Keytracking
- 3 Hüllkurven (Lautstärke, Filter, Modulation)
- 2 LFOs (5 Formen)
- Glide
- Sättigung, Chorus, Stereo-Echo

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

Voraussetzungen: CMake ab 3.22 und ein C++20-Compiler (Visual Studio 2022 oder neuer, oder Xcode). JUCE 8 wird automatisch geladen.

```
cmake -S . -B build
cmake --build build --config Release
```

Unter Windows wird zusätzlich das WebView2-SDK gebraucht (siehe `.github/workflows/build.yml`).

## Aufbau

| Pfad | Inhalt |
|---|---|
| `Source/Genes.*` | Gen-Tabelle mit Bereichen und Grundwerten |
| `Source/Seed.*` | Samen, Äste, Undo/Redo, Bibliothek |
| `Source/Synth.*` | Klangerzeugung |
| `Source/PluginProcessor.*` | Plugin, Befehle der Oberfläche, Zustand speichern |
| `Source/PluginEditor.*` | eingebettete Web-Oberfläche |
| `ui/index.html` | Oberfläche |
| `tests/EngineTest.cpp` | Tests ohne Oberfläche |
| `prototype/` | ursprünglicher Browser-Prototyp mit Akkord-Generator |

## Fahrplan

1. ✅ Instrument: Erbgut, Grundwerte, UUID-Bibliothek, Undo/Redo
2. Akkord-Generator als MIDI-Erzeuger, synchron zum Tempo der DAW
3. Sample-Zucht (Sample laden, Erbgut annähern)
4. Keimling Studio: Arrangement mit bis zu 64 Spuren, Mixer-Overlay, FX pro Spur, VST3-Host

## Lizenz

JUCE steht unter eigener Lizenz (AGPLv3 oder kommerziell, mit kostenloser Stufe bis zu einer Umsatzgrenze). Vor einem Verkauf die Bedingungen auf juce.com prüfen.
