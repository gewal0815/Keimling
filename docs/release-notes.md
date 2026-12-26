**Neu nach 0.6.0: die KI kostet viel weniger**

- Das fertige Stück hört jetzt ein viel günstigeres Modell an, dreimal gleichzeitig, und nur was die Mehrheit bemängelt, wird geändert. Eine „Neue Variation“ kostet meist um 0,3 Cent statt fast 4.

**Neu in 0.6.0: alles klingt zusammen**

- Kick und Schlagzeug sind trocken: kein Hall, kein Echo, keine Stimmung, kein Ducking. Effekte kommen erst im Arrangement dazu. Ältere Projekte: der voreingestellte Hall-Weg auf Drums und Keimling wird beim Öffnen auf null gesetzt, selbst eingestellte Werte bleiben.
- Alle Spuren liegen auf dem Raster des Schlagzeugs. Bass, Fläche, Arpeggio, Harmonie und Melodie werden Ton für Ton aufeinander abgestimmt: lange Töne gehören zum Akkord, nichts reibt sich, nichts klingt in den nächsten Akkord. Das gilt auch ohne KI. Von Hand gesetzte Töne bleiben unberührt.
- Klänge in Keimlingen und Spuren setzen sofort ein, enden vor dem nächsten Akkord, und ihr Echo läuft im Tempo.
- Die 81 fertigen Keimlinge sind entfernt. 64 neue in acht Stilen: EDM, House, Techno, Trance, Future Bass, Synthwave, Elektronisch, Ruhig. Nur mit gemessenen Instrumenten, einzeln von einer hörenden KI geprüft. Eigene Keimlinge bleiben.
- „Neue Variation“ und neue Spuren mit KI: Nach Jev hört eine zweite KI das fertige Stück an, ändert Lautstärke, Klang oder Linie einer Spur und hört noch einmal. Die bessere Fassung bleibt. Teile eigener Lieder werden nie verschickt.
- Behoben: Zwei Vorlagen spielten Triolen gegen das Schlagzeug, und ein weiterwachsender Keimling konnte die Tonart wechseln.

**Seit 0.5.0: Schlagzeug, Sequenzen, ganze Songs und ein größerer Klangkern**

- Schlagzeug statt nur Kick: Kick, Hi-Hat, Shaker und Clap, jedes Teil mit eigenem Klang, Pegel und Dichte und je Phase ein- und ausschaltbar. Der Kick lässt sich auf die Tonart stimmen und schafft sich Platz im Bass.
- Kommt das Schlagzeug dazu, beginnt alles auf der Eins. Mit KI-Schlüssel schreibt die KI Bass, Arpeggio, Harmonie und Melodie passend zum Beat neu.
- „Neue Variation“ mit KI plant den ganzen Song: Sie prüft, was da ist, ergänzt, was fehlt, und legt fest, wer in welcher Phase spielt. Jev lehnt ab, bis es passt, höchstens drei Runden. Ein Schritt zurück nimmt alles zurück. Ohne KI ordnet Keimling den Verlauf selbst.
- 39 Sequenzen für Bass, Pad, Arpeggio und Melodie. Sie kennen nur Plätze im Akkord und passen deshalb zu jedem Akkord, auch wenn er mitten im Takt wechselt. „Züchten“ kreuzt drei davon zu einer neuen.
- 14 aufgenommene Instrumente (Flügel, Harfe, Marimba, Saxofon und mehr) als Quelle in der DNA, dazu klingende Saite, Wellenfalter und Vokale. 37 neue Klänge.
- Klangkern: weniger Nebengeräusche in hohen Tönen, weniger Rechenzeit und viel weniger Speicher.
- Alle 81 fertigen Keimlinge sind neu besetzt und spielen durch alle fünf Phasen.
- Behoben: Fiel eine Note genau auf die Grenze zwischen zwei Audioblöcken, konnte sie fehlen, auch auf der Eins.

**Seit 0.4.0: fünf Phasen, mehr Spuren, Kick und Node-Fenster**

- Phasen: Keimen, Wachsen, Wuchern (treibt auf die Blüte zu), Blühen und Welken (Ruhe danach, am Anfang aus). Rechtsklick auf eine Phase stellt alles ein, auch wer darin spielt. „Phasen würfeln“ mischt die Reihenfolge, der farbige Streifen zeigt sie.
- „Takte“ ist die Länge des Loops. 4, 8, 16, 32 und Alle ändern nur die Ansicht. Strg und Mausrad zoomt, beim Spielen bleibt die Stelle in der Mitte. Die Länge der Phasen bleibt davon unberührt.
- „+ Spur“: Harmonie, Melodie, zweites Arpeggio und ein 4/4-Kick mit acht 808- und 909-Klängen.
- Akkorde und Noten markieren (Strg, Umschalt oder Rahmen), mit Rechtsklick ändern.
- Doppelklick öffnet das Node-Fenster: Akkorde und Noten eines Takts von Hand, mit Beispielen nach Stil oder mit KI. „Vorhören“ spielt einmal den Takt davor, den geänderten und den danach.
- Nach einem Akkordwechsel fragt Keimling: im Keimling sichern, als Kopie oder später.
- 16 neue Keimlinge: Trance, House, Techno, Future Bass.
- Achtung: Der Host-Parameter „Phase“ hat zwei Werte mehr. Alte Automation dieses einen Parameters bitte neu zeichnen.

**Seit 0.3.0: Akkorde wechseln auch im Takt**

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
