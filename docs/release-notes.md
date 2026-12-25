**Neu in 0.3.0: Akkorde wechseln auch im Takt**

- Rechtsklick auf „Neue Variation“ öffnet die Einstellungen dazu. Jede Auswahl spielt sofort und lässt sich zurücknehmen.
- Akkordwechsel auf 1/2, 1/4, 1/8 oder 1/16. Der Grundakkord auf der Eins bleibt, Bass, Pad und Arpeggio folgen jedem Wechsel.
- Quantisieren von Aus bis 1/128, gerade, triolisch und punktiert.
- 36 Vorlagen für EDM, Elektronisch, Trance, House, Techno und mehr. Eigene speichern, laden und löschen.
- Mit KI-Schlüssel (Mehr, KI) schreibt auch die KI Akkordwechsel, Jev prüft sie.
- Behoben: die rote Fehlermeldung über der Kopfzeile bei langen Schleifen.

**Seit 0.2.1: Musik läuft weiter, während ein Lied getrennt wird**

- Die Trennung rechnet jetzt in einem eigenen Programm im Hintergrund, mit niedrigem Vorrang und eigenem Speicher. Einige Prozessorkerne bleiben immer für Audio frei. Dafür dauert ein Lied etwas länger. Abbrechen wirkt sofort.
- Oben steht, wie viele Aussetzer es in der letzten Minute gab und woher sie kommen: Rechenzeit, System unterbricht, Treiber/USB oder beim Laden.
- In einer DAW gibt es das eigene Programm nicht, dort bleiben nur Kerne frei.

**Seit 0.2.0: ein Lied auf den Ästen**

- „Lied laden“ links oben auf der Pflanze: WAV oder MP3 bis 5 Minuten. Keimling trennt Bass, Akkorde, Pads, Lead und Stimme und setzt Schnipsel davon auf die sieben Äste. Kick und Schlagzeug bleiben draußen.
- Innen am Ast „neu gewachsen“, außen „100 % gekreuzt“. Klang-DNA, Makros und „Neue Äste“ wirken auf die Schnipsel.
- Rechtsklick auf einen Ast zeigt alle Schnipsel zum Anhören und Auswählen.
- Alles rechnet auf deinem Computer. Beim ersten Lied werden einmalig rund 440 MB geladen, danach braucht ein Lied einige Minuten. Dafür sollten rund 2,5 GB Arbeitsspeicher frei sein.

**Außerdem drin** (Vorabstand, noch nicht im Hauptzweig): dichtere Akkorde und Variationen, Klänge aus der DNA, KI-Vorschläge, kleinere Audiopuffer, Zoom wie in Cubase, Marker und MIDI-Dateien.

**Installieren**

- Windows: `Keimling-Windows-App.zip` entpacken und `Keimling.exe` starten. Für die DAW den Inhalt von `Keimling-Windows-VST3.zip` nach `C:\Program Files\Common Files\VST3` kopieren.
- macOS (ab 11, Intel und Apple Silicon), falls hier Dateien dafür liegen: `Keimling-macOS-App.zip`, VST3 oder AU. Die Dateien sind nicht bei Apple beglaubigt: beim ersten Start Rechtsklick, „Öffnen“.

Vorabversion zum Ausprobieren. Projekte, die ein Lied benutzen, brauchen dessen Ordner aus `Keimling/Lieder` auch auf einem anderen Computer.
