// Test der Arrangement-Oberfläche: ui/studio.html in Chromium gegen das echte Backend (studio_bridge).
//   cmake -S . -B build -DKEIMLING_BUILD_PLUGIN=ON -DKEIMLING_BUILD_UI_BRIDGE=ON && cmake --build build --target studio_bridge
//   node tools/ui-test/studio-ui.test.cjs build/plugin/studio_bridge_artefacts/Release/studio_bridge [Ordner für Bilder]
// Unter Linux ohne Bildschirm mit xvfb-run starten. Braucht playwright.
const { chromium } = require('playwright'), { spawn } = require('child_process'), path = require('path'), rl = require('readline');
const [bin, shots] = process.argv.slice(2);
let fails = 0;
const ok = (c, m) => { console.log((c ? 'ok: ' : 'FEHLER: ') + m); if (!c) fails++; };
(async () => {
  const be = spawn(bin, [], { stdio: ['pipe', 'pipe', 'inherit'] }), wait = new Map(); let id = 0;
  rl.createInterface({ input: be.stdout }).on('line', l => { let m; try { m = JSON.parse(l); } catch (e) { return; } wait.get(m.id)?.(m.r); wait.delete(m.id); });
  const call = (name, args) => new Promise(r => { wait.set(++id, r); be.stdin.write(JSON.stringify({ id, name, args: args || {} }) + '\n'); });
  const br = await chromium.launch({ ignoreDefaultArgs: ['--hide-scrollbars'] }), page = await br.newPage({ viewport: { width: 1440, height: 900 } }), errs = [];
  page.setDefaultTimeout(3000);
  page.on('pageerror', e => errs.push(e.message)); page.on('console', m => m.type() === 'error' && errs.push(m.text()));
  await page.exposeFunction('__be', call);
  await page.addInitScript(() => {
    const L = {}, fire = (n, x) => (L[n] || []).forEach(f => f(x));
    window.__JUCE__ = { backend: { addEventListener: (n, f) => (L[n] ??= []).push(f), emitEvent: async (_, p) => fire('__juce__complete', { promiseId: p.resultId, result: await window.__be(p.params[0], p.params[1]) }) } };
    (async function tick() { fire('tick', await window.__be('tick')); setTimeout(tick, 33); })();
  });
  await page.goto('file://' + path.resolve(__dirname, '../../plugin/ui/studio.html'));
  await page.waitForSelector('.th');
  const proj = () => call('project'), pause = ms => page.waitForTimeout(ms), shot = n => shots && page.screenshot({ path: path.join(shots, n + '.png') });
  const lanes = async () => page.locator('#lanes').boundingBox();
  const at = async (beat, y) => { const b = await lanes(); return [b.x + beat * 24, b.y + y]; };
  const drag = async (a, b, mod) => { if (mod) await page.keyboard.down(mod); await page.mouse.move(...a); await page.mouse.down(); await page.mouse.move((a[0] + b[0]) / 2, (a[1] + b[1]) / 2); await page.mouse.move(...b); await pause(20); await page.mouse.up(); if (mod) await page.keyboard.up(mod); await pause(250); };
  const clips = async i => (await proj()).tracks[i].clips.slice().sort((a, b) => a.start - b.start);
  const key = async k => { await page.keyboard.press(k); await pause(250); };

  let p = await proj();
  ok(p.tracks.length === 2 && await page.locator('.th').count() === 2, 'Startprojekt mit Keimling und Drums');
  ok(await page.locator('.th button.e').count() === 2, 'jede Spur hat einen e-Knopf');
  await shot('1-start');

  // e: Drums-Ansicht als Fenster auf und zu
  await page.locator('.th').nth(1).locator('button.e').click(); await pause(150);
  ok(await page.locator('.fw .knob').count() > 0, 'e öffnet die Drums-Ansicht');
  ok(await page.locator('.th').nth(1).locator('button.e.on').count() === 1, 'e leuchtet, solange die Ansicht offen ist');
  await page.locator('.th').nth(1).locator('button.e').click();
  ok(await page.locator('.fw').count() === 0, 'e schließt sie wieder');
  // e: Keimling öffnet ein eigenes Fenster des Programms
  await page.locator('.th').nth(0).locator('button.e').click(); await pause(700);
  ok((await call('tick')).open.includes(p.tracks[0].id), 'e öffnet Keimling als Fenster');
  ok(await page.locator('.th').nth(0).locator('button.e.on').count() === 1, 'e der Keimling-Spur leuchtet');
  await page.locator('.th').nth(0).locator('button.e').click(); await pause(400);
  ok(!(await call('tick')).open.length, 'e schließt das Keimling-Fenster');

  // Spur hinzufügen: Keimling steht oben
  await page.click('#addTrack');
  ok(await page.locator('.pi').first().innerText().then(t => t.startsWith('Keimling')), 'Keimling steht oben in der Instrumentliste');
  await shot('2-spur-hinzufuegen');
  await page.fill('#pickF', 'synth'); await key('Enter'); await pause(300);
  p = await proj(); ok(p.tracks.length === 3 && p.tracks[p.sel].inst === 0, 'Synth-Spur über Suche + Enter angelegt');
  ok(await page.locator('.fw').count() === 1, 'neue Spur öffnet gleich ihre Ansicht');
  await shot('3-synth-ansicht');
  await page.locator('.fw .bar button').click();
  const si = p.sel, sy = si * 58 + 30, di = p.tracks.findIndex(t => t.inst === 1), dy = di * 58 + 30;

  // Inspektor: Insert einfügen, Ansicht öffnen
  await page.locator('#insp .n.empty').first().click(); await page.fill('#pickF', 'hall'); await key('Enter'); await pause(300);
  p = await proj(); ok(p.tracks[si].fx.length === 1, 'Insert über den Inspektor eingefügt');
  ok(await page.locator('.fw .knob').count() > 2, 'Effekt-Ansicht offen'); await shot('4-insert'); await page.locator('.fw .bar button').click();

  // Clips: Stift, Rahmen, Ziehen, Kopieren, Rand, Schere, Kleber
  await key('8'); await drag(await at(0.2, sy), await at(3.8, sy)); await key('1');
  let c = await clips(si); ok(c.length === 1 && c[0].start === 0 && c[0].len === 4, 'Stift zeichnet einen Clip');
  await page.mouse.click(...await at(30, rowsEnd(p))); // ins Leere: Auswahl aufheben, Tastatur im Arrangement
  await call('notes', { track: p.tracks[si].id, clip: c[0].id, notes: [[0, 1, 60, .8], [1, 1, 64, .8], [2, 1, 67, .8], [3, 1, 72, .8]] }); await pause(300);
  await drag(await at(2, sy), await at(10, sy)); c = await clips(si); ok(c[0].start === 8, 'Clip verschoben');
  await drag(await at(10, sy), await at(14, sy), 'Alt'); c = await clips(si); ok(c.length === 2 && c[1].start === 12, 'Alt+Ziehen kopiert');
  await drag(await at(12.1, sy), await at(13.1, sy)); c = await clips(si); ok(c[1].start === 13 && c[1].len === 3 && c[1].notes[1][0] === 0, 'linker Rand kürzt, Noten bleiben in der Zeit');
  await key('Control+a'); await key('Control+d'); p = await proj(); ok((await clips(si)).length === 4 && p.tracks[di].clips.length === 2, 'Strg+A und Strg+D duplizieren alles');
  const u = p.undo; await key('Control+z'); ok((await clips(si)).length === 2 && (await proj()).tracks[di].clips.length === 1, 'ein Undo-Schritt für alle Clips');
  await page.mouse.click(...await at(9, sy)); await key('Control+c'); await call('seek', { beat: 20 }); await pause(100); await key('Control+v');
  c = await clips(si); ok(c.length === 3 && c[2].start === 20 && c[2].notes.length === 4, 'Einfügen an der Abspielposition');
  await key('3'); await page.mouse.click(...await at(22, sy)); await pause(250); c = await clips(si); ok(c.length === 4 && c[2].len === 2, 'Schere teilt');
  await key('4'); await page.mouse.click(...await at(21, sy)); await pause(250); c = await clips(si); ok(c.length === 3 && c[2].len === 4 && c[2].notes.length === 4, 'Kleber verbindet');
  await key('7'); await page.mouse.click(...await at(21, sy)); await pause(250); ok((await clips(si))[2].mute, 'Stumm-Werkzeug');
  await key('1'); await drag(await at(7, sy + 20), await at(26, sy - 25)); await key('Delete'); ok((await clips(si)).length === 0, 'Rahmen wählt aus, Entf löscht');
  await key('Control+z'); ok((await clips(si)).length === 3, 'Undo holt die Clips zurück');

  // Automation: Spur aufklappen, Punkte setzen, ziehen, löschen
  await page.locator('.th').nth(si).locator('button', { hasText: /^A$/ }).click(); await pause(300);
  ok(await page.locator('.ah').count() === 1, 'A zeigt die Automationsspur'); const ay = (si + 1) * 58;
  await page.mouse.click(...await at(4, ay + 40)); await pause(250); await page.mouse.click(...await at(12, ay + 10)); await pause(250);
  p = await proj(); ok(p.autom[0].pts.length === 2 && p.autom[0].pts[0][0] === 4 && p.autom[0].pts[1][1] > p.autom[0].pts[0][1], 'Klick setzt Automationspunkte');
  await drag(await at(12, ay + 10), await at(16, ay + 30)); p = await proj(); ok(p.autom[0].pts.length === 2 && p.autom[0].pts[1][0] === 16, 'Punkt verschoben');
  await page.mouse.click(...await at(16, ay + 30), { button: 'right' }); await pause(250); ok((await proj()).autom[0].pts.length === 1, 'Rechtsklick löscht den Punkt');
  await key('8'); await drag(await at(16, ay + 45), await at(28, ay + 8)); await key('1'); ok((await proj()).autom[0].pts.length >= 3, 'Stift zeichnet eine Kurve');
  await page.locator('.ah button', { hasText: '+' }).click(); await page.fill('#pickF', '1. hall'); await pause(50);
  ok(await page.locator('.pi').count() > 2, 'Parameterliste enthält die Regler des Inserts'); await page.fill('#pickF', 'pan'); await key('Enter'); await pause(250);
  ok(await page.locator('.ah').count() === 2, 'zweite Automationsspur');

  // Automation wirkt beim Abspielen
  await call('autoSet', { target: 't:' + p.tracks[si].id + '.vol', pts: [[0, .1], [4, .9]] }); await call('seek', { beat: 0 }); await pause(150);
  await key('Space'); await pause(1000); const v = (await proj()).tracks[si].vol; ok(v > .15 && v < .95, 'Automation fährt den Pegel (' + v + ')'); await shot('5-automation');
  await key('Space'); await key('Home');

  // Key-Editor
  await page.mouse.dblclick(...await at(9, sy)); await pause(400); const E = await page.locator('#ed').boundingBox();
  await page.mouse.dblclick(E.x + 44 + 2.6 * 60, E.y + 40); await pause(300); c = await clips(si); ok(c[0].notes.length === 5, 'Doppelklick zeichnet eine Note');
  await key('ArrowUp'); ok((await clips(si))[0].notes[4][2] === c[0].notes[4][2] + 1, 'Pfeil transponiert die Note');
  await key('Control+a'); await key('Delete'); ok((await clips(si))[0].notes.length === 0, 'alle Noten gelöscht'); await key('Control+z');

  // Instrument wechseln, Mixer
  await page.locator('.th').nth(si).locator('.slot').click(); await page.fill('#pickF', 'drums'); await key('Enter'); await pause(300);
  p = await proj(); ok(p.tracks[si].inst === 1 && p.tracks[si].clips.length === 3 && p.tracks[si].fx.length === 1, 'Instrument gewechselt, Clips und Inserts bleiben');
  await page.locator('.fw .bar button').click(); await page.evaluate(() => document.activeElement.blur());
  await key('F3'); await pause(200); ok(await page.locator('.strip').count() === p.tracks.length + 3, 'Mixer'); ok(await page.locator('.strip button.e').count() >= p.tracks.length + 3, 'e-Knöpfe im Mixer'); await shot('6-mixer'); await key('F3');
  // Spur löschen und zurückholen
  await call('delTrack', { id: p.tracks[si].id }); ok(!(await proj()).autom.length, 'gelöschte Spur nimmt ihre Automation mit'); await call('undo'); ok((await proj()).autom.length === 2, 'Undo bringt beides zurück'); await pause(300);
  // Audio: Datei hineinziehen, Wellenform, Blende, Lautstärke, Schere; dann aufnehmen
  await call('new', { demo: false }); await call('transport', { loop: false, bpm: 120 }); await pause(300);
  await page.evaluate(() => {
    const sr = 48000, n = sr * 6, b = new ArrayBuffer(44 + n * 2), v = new DataView(b), t = (o, s) => [...s].forEach((c, i) => v.setUint8(o + i, c.charCodeAt(0)));
    t(0, 'RIFF'); v.setUint32(4, 36 + n * 2, true); t(8, 'WAVEfmt '); v.setUint32(16, 16, true); v.setUint16(20, 1, true); v.setUint16(22, 1, true); v.setUint32(24, sr, true); v.setUint32(28, sr * 2, true); v.setUint16(32, 2, true); v.setUint16(34, 16, true); t(36, 'data'); v.setUint32(40, n * 2, true);
    for (let i = 0; i < n; i++) v.setInt16(44 + i * 2, 26000 * Math.sin(i * .05) * Math.exp(-(i % 24000) / 5000), true);
    const dt = new DataTransfer(); dt.items.add(new File([b], 'Schleife.wav'));
    const S = document.getElementById('scrollY'), r = document.getElementById('lanes').getBoundingClientRect(), o = { dataTransfer: dt, bubbles: true, cancelable: true, clientX: r.left + 4 * 24 + 3, clientY: r.top + 20 };
    S.dispatchEvent(new DragEvent('dragover', o)); S.dispatchEvent(new DragEvent('drop', o));
  });
  for (let i = 0; i < 30 && !(await proj()).tracks.length; i++) await pause(100); await pause(500);
  p = await proj(); let a = p.tracks[0] && p.tracks[0].clips[0];
  ok(a && p.tracks[0].inst === 4 && a.name === 'Schleife' && a.start === 4 && Math.abs(a.len - 12) < 1e-4, 'hineingezogene Datei liegt als Audio-Clip auf dem Raster');
  await page.mouse.click(...await at(10, 45)); await pause(100);
  await drag(await at(4.2, 22), await at(6, 22)); a = (await clips(0))[0]; ok(a.fadeIn > .7 && a.fadeIn < 1.1 && a.start === 4, 'Einblenden mit dem Griff (' + a.fadeIn + ' s)');
  await drag(await at(10, 36), await at(10, 41)); a = (await clips(0))[0]; ok(a.gain < .95 && a.start === 4, 'Clip-Lautstärke gezogen (' + a.gain + ')');
  await drag(await at(15.9, 45), await at(22, 45)); a = (await clips(0))[0]; ok(Math.abs(a.len - 12) < 1e-4, 'Clip nicht länger als die Datei');
  await key('3'); await page.mouse.click(...await at(8, 48)); await pause(250); await key('1'); c = await clips(0); ok(c.length === 2 && Math.abs(c[1].offset - 2) < 1e-4, 'Schere teilt Audio');
  await key('4'); await page.mouse.click(...await at(6, 48)); await pause(250); await key('1'); ok((await clips(0)).length === 1, 'Kleber setzt es wieder zusammen');
  await page.locator('#addAudio').click(); await page.locator('#menu div', { hasText: 'Aufnehmen' }).click(); await pause(400);
  p = await proj(); ok(p.tracks.length === 2 && p.tracks[1].inst === 4 && p.tracks[1].arm, 'neue Audio-Spur ist aufnahmebereit'); await page.locator('.fw .bar button').click();
  await call('seek', { beat: 4 }); await pause(100); await page.click('#bRec'); await pause(1500); await shot('7-aufnahme'); await page.click('#bStop'); await pause(900);
  c = (await proj()).tracks[1].clips; ok(c.length === 1 && Math.abs(c[0].start - 4) < .1 && c[0].len > 2 && !(await call('tick')).r, 'Aufnahme liegt als Clip auf der Spur');
  await page.mouse.click(...await at(6, 58 + 45)); await pause(300); await shot('8-audio');
  // Gruppen: zwei Spurköpfe mit Strg wählen, Gruppe anlegen, Ausgang im Inspektor und im Mixer
  await call('new', { demo: true }); await pause(400);
  await page.locator('.th').nth(0).locator('.no').click(); await page.locator('.th').nth(1).locator('.no').click({ modifiers: ['Control'] });
  await page.locator('.th').nth(1).locator('.no').click({ button: 'right' }); await page.locator('#menu div', { hasText: 'Neue Gruppe aus 2 Spuren' }).click(); await pause(400);
  p = await proj(); const g = p.tracks[2]; ok(p.tracks.length === 3 && g.inst === 5 && p.tracks[0].out === g.id && p.tracks[1].out === g.id, 'Gruppe aus zwei gewählten Spuren');
  ok(await page.locator('.th').nth(2).locator('button.e').count() === 0 && await page.locator('#insp .members .n').count() === 2, 'Inspektor zeigt die Spuren der Gruppe'); await shot('9-gruppe');
  await page.locator('#insp .members .n').first().click(); await pause(200); await page.locator('#insp select[title^="Ausgang"]').selectOption(''); await pause(300);
  ok(!(await proj()).tracks[0].out, 'Ausgang im Inspektor gewählt');
  await key('F3'); await pause(200); await page.locator('.strip').nth(0).locator('select.out').selectOption(g.id); await pause(300);
  ok((await proj()).tracks[0].out === g.id, 'Ausgang im Mixer gewählt'); await shot('10-mixer-gruppe'); await key('F3'); await pause(150);
  // FX-Kanal über den Send-Knopf, Mixer unten, Sidechain
  await page.locator('.th').nth(1).locator('.no').click(); await page.locator('#insp .sends .add').click(); await pause(150); await page.fill('#pickF', 'chorus'); await key('Enter'); await pause(500);
  p = await proj(); const f = p.tracks[3]; ok(f && f.inst === 6 && f.fx[0].kind === 'chorus' && p.tracks[1].sends[0].to === f.id, 'FX-Kanal über den Send-Knopf');
  ok(await page.locator('.fw').count() === 1, 'das Fenster des Effekts ist offen'); await page.locator('.fw .bar button').click();
  await page.locator('#tabs [data-t=mix]').click(); await pause(300); ok(await page.locator('#dock .strip').count() === 7, 'Mixer unten angedockt');
  await page.locator('#dock .strip').nth(1).locator('.sends input').scrollIntoViewIfNeeded(); const sl = await page.locator('#dock .strip').nth(1).locator('.sends input').boundingBox(); await drag([sl.x + sl.width / 2, sl.y + sl.height / 2], [sl.x + sl.width * .8, sl.y + sl.height / 2]); await pause(250);
  ok((await proj()).tracks[1].sends[0].level > .7, 'Send im Mixer aufgedreht');
  const fa = await page.locator('#dock .strip').nth(2).locator('.fader input').boundingBox(); await drag([fa.x + fa.width / 2, fa.y + fa.height * .22], [fa.x + fa.width / 2, fa.y + fa.height * .6]); await pause(250);
  const gv = (await proj()).tracks[2].vol; ok(fa.height > 4 * fa.width && gv > .3 && gv < .5, 'Fader steht senkrecht und lässt sich ziehen (' + gv + ')'); await shot('11-mixer-unten');
  await call('addFx', { target: 't:' + p.tracks[0].id, kind: 'comp' }); await pause(200); await page.locator('.th').nth(0).locator('.no').click(); await page.locator('#tabs [data-t=ins]').click(); await pause(250);
  await page.locator('.side select').selectOption(p.tracks[1].id); await pause(250); ok((await proj()).tracks[0].fx[0].key === p.tracks[1].id, 'Sidechain gewählt'); await shot('12-sidechain');
  // Einfrieren und Auftauen über das Spurmenü
  await page.locator('.th').nth(1).locator('.no').click({ button: 'right' }); await page.locator('#menu div', { hasText: 'Einfrieren' }).click();
  for (let i = 0; i < 200 && !(await proj()).tracks[1].frozen; i++) await pause(100);
  await pause(300); ok((await proj()).tracks[1].frozen && (await page.locator('.th').nth(1).locator('.slot').textContent()).startsWith('❄'), 'Spur eingefroren'); await shot('13-eingefroren');
  await page.locator('.th').nth(1).locator('.slot').click(); ok((await page.locator('#toast').textContent()).includes('eingefroren') && !await page.locator('#pick.open').count(), 'Hinweis statt Instrumentwechsel');
  const fc = (await clips(1))[0]; await drag(await at(3, 58 + 12), await at(11, 58 + 12)); await pause(200); ok((await clips(1))[0].start === fc.start, 'Clips der eingefrorenen Spur bleiben liegen');
  await page.locator('#insp button', { hasText: 'Auftauen' }).click(); await pause(400); ok(!(await proj()).tracks[1].frozen, 'aufgetaut');
  // Marker und MIDI
  const ru = await page.locator('#ruler').boundingBox(), sc = () => page.evaluate(() => document.getElementById('hs').scrollLeft / 24), mx = async b => [ru.x + (b - await sc()) * 24, ru.y + 37];
  await page.evaluate(() => document.getElementById('hs').scrollLeft = 0); await pause(200);
  await page.mouse.dblclick(...await mx(8)); await pause(300); ok((await proj()).markers.length === 1 && (await proj()).markers[0].start === 8, 'Doppelklick setzt einen Marker');
  await drag([(await mx(8))[0] + 3, ru.y + 37], [(await mx(16))[0] + 3, ru.y + 37]); ok((await proj()).markers[0].start === 16, 'Marker verschoben');
  await call('seek', { beat: 4 }); await pause(150); await page.mouse.click(ru.x + 2, ru.y + 80); await key('Insert'); ok((await proj()).markers.map(m => m.start).join() === '4,16', 'Einfg setzt einen an der Position');
  await key('Shift+N'); ok(Math.abs((await call('tick')).b - 16) < .01, 'Umschalt+N springt zum nächsten'); await key('Shift+Digit1'); ok(Math.abs((await call('tick')).b - 4) < .01, 'Umschalt+1 springt zum ersten');
  await page.mouse.click((await mx(4))[0] + 3, ru.y + 37, { button: 'right' }); await page.locator('#menu div', { hasText: 'Umbenennen' }).click(); await page.locator('#menu input').fill('Strophe'); await page.locator('#menu input').press('Enter'); await pause(300);
  ok((await proj()).markers[0].name === 'Strophe', 'Marker umbenannt');
  const mid = [0x4d, 0x54, 0x68, 0x64, 0, 0, 0, 6, 0, 0, 0, 1, 0, 96, 0x4d, 0x54, 0x72, 0x6b, 0, 0, 0, 12, 0, 0x90, 60, 100, 96, 0x80, 60, 0, 0, 0xff, 0x2f, 0], n0 = (await proj()).tracks.length;
  await page.evaluate(m => { const d = new DataTransfer(), l = document.getElementById('scrollY'), r = l.getBoundingClientRect(); d.items.add(new File([new Uint8Array(m)], 'Melodie.mid')); for (const t of ['dragover', 'drop']) l.dispatchEvent(new DragEvent(t, { dataTransfer: d, clientX: r.x + 262 + 24 * 8, clientY: r.bottom - 5, bubbles: true, cancelable: true })); }, mid); await pause(500);
  p = await proj(); ok(p.tracks.length === n0 + 1 && p.tracks[n0].name === 'Melodie' && p.tracks[n0].clips[0].start === 8 && p.tracks[n0].clips[0].notes.length === 1, 'MIDI-Datei hineingezogen: neue Spur'); await shot('14-marker-midi');
  // Zoom wie in Cubase: Lineal, Lupe, Tasten, Regler, zurück; im Arrangement und im Key-Editor
  await call('new', { demo: true }); await call('transport', { loop: false }); await call('seek', { beat: 0 }); await pause(300);
  const wid = () => page.evaluate(() => { const c = document.getElementById('hs'); return c.firstElementChild.offsetWidth; }), W0 = await wid(), RU = await page.locator('#ruler').boundingBox(), near = (a, b, t = .06) => Math.abs(a / b - 1) < t;
  await page.mouse.move(RU.x + 300, RU.y + 20); await page.mouse.down(); await page.mouse.move(RU.x + 300, RU.y + 50); await page.mouse.move(RU.x + 300, RU.y + 80); await page.mouse.up(); await pause(150);
  ok(near(await wid(), W0 * 2), 'im Lineal nach unten ziehen zoomt hinein (' + (await wid()) / W0 + ')'); await shot('15-zoom-lineal');
  await key('Alt+z'); ok(near(await wid(), W0), 'Alt+Z nimmt den Zoom zurück'); await key('Alt+Shift+Z'); ok(near(await wid(), W0 * 2), 'Alt+Umschalt+Z holt ihn wieder'); await key('Alt+z');
  const rowH = i => page.evaluate(i => document.querySelectorAll('.th')[i].offsetHeight, i), h0 = await rowH(0);
  await page.mouse.click(...await at(3, 40)); await key('Alt+s'); ok(await wid() > W0 * 1.1 && await rowH(0) > 3 * h0, 'Alt+S: der gewählte Clip füllt das Fenster'); await shot('16-zoom-auswahl');
  await key('Alt+z'); await key('Alt+z'); ok(await rowH(0) === h0, 'und zurück');
  await key('z'); ok(await rowH(0) > 60 && await rowH(1) === 28, 'Z: gewählte Spur groß, andere klein'); await key('z'); ok(await rowH(0) === h0 && await rowH(1) === h0, 'Z noch einmal: wie vorher');
  await key('Control+ArrowDown'); ok(await rowH(0) > h0 && await rowH(1) === h0, 'Strg+Pfeil: nur die gewählte Spur'); await key('Control+ArrowUp');
  const la = await lanes(); await page.mouse.move(la.x + 200, la.y + 30); await page.keyboard.down('Control'); await page.mouse.wheel(0, -100); await page.keyboard.down('Shift'); await page.mouse.wheel(0, -100); await page.keyboard.up('Shift'); await page.keyboard.up('Control'); await pause(200);
  ok(near(await wid(), W0 * 1.2) && near(await rowH(0), h0 * 1.2), 'Strg+Mausrad: Breite, mit Umschalt: Höhe'); await key('Shift+F'); await pause(100);
  await key('6'); const w1 = await wid(); await page.mouse.click(la.x + 200, la.y + 30); await pause(150); ok(near(await wid(), w1 * 1.6), 'Lupe: Klick zoomt hinein'); await page.keyboard.down('Alt'); await page.mouse.click(la.x + 200, la.y + 30); await page.keyboard.up('Alt'); await pause(150); ok(near(await wid(), w1), 'Lupe mit Alt: heraus');
  await drag([la.x + 100, la.y + 20], [la.x + 200, la.y + 60]); ok(await wid() > w1 * 5, 'Lupe: Rahmen aufziehen'); await key('1'); await key('Shift+F'); await shot('17-zoom-alles');
  const zs = await page.locator('#hbar .zs').boundingBox(); await page.mouse.click(zs.x + zs.width * .9, zs.y + 7); await pause(150); ok(await wid() > w1 * 5, 'Zoom-Regler'); await key('Shift+F');
  await page.mouse.dblclick(la.x + 60, la.y + 90); await pause(400); const Eb = await page.locator('#ed').boundingBox(), eW = () => page.evaluate(() => document.getElementById('edH').firstElementChild.offsetWidth), eH = () => page.evaluate(() => document.getElementById('edV').firstElementChild.offsetHeight), e0 = await eW(), eh0 = await eH(), a1 = await wid();
  await page.mouse.move(Eb.x + 300, Eb.y + 8); await page.mouse.down(); await page.mouse.move(Eb.x + 300, Eb.y + 40); await page.mouse.move(Eb.x + 300, Eb.y + 68); await page.mouse.up(); await pause(150); ok(near(await eW(), e0 * 2) && await wid() === a1, 'Lineal im Key-Editor zoomt nur den Editor'); await shot('18-zoom-editor');
  await key('Alt+z'); ok(near(await eW(), e0), 'Zoom im Editor zurück'); await key('Shift+H'); ok(await eH() > eh0 * 1.1, 'Umschalt+H: höhere Tasten'); await key('h'); ok(near(await eW(), e0 * 1.25) && await wid() === a1, 'H zoomt im Editor, wenn er aktiv ist');
  await key('Shift+F'); await pause(100); await shot('19-editor-alles'); ok(await page.evaluate(() => { const h = document.getElementById('edH'); return h.scrollLeft < 2; }), 'ganzer Clip im Editor');
  await page.mouse.click(Eb.x + 400, Eb.y + 8); await pause(200); ok((await call('tick')).b > 1, 'Klick im Editor-Lineal setzt die Position');
  await page.mouse.move(la.x + 200, la.y + 30); await page.keyboard.down('Control'); await page.mouse.wheel(0, -100); await page.keyboard.up('Control'); await key('Control+ArrowDown'); await pause(1500); const wv = await wid(), hv = [await rowH(0), await rowH(1)].join(); await page.reload(); await page.waitForSelector('.th'); await pause(500);
  ok(near(await wid(), wv, .01) && [await rowH(0), await rowH(1)].join() === hv, 'Zoom und Spurhöhen sind nach dem Neuladen wieder da');
  // Spur ganz nach unten ziehen
  await page.mouse.click(la.x + 500, la.y + 300); const h1 = await page.locator('.th').nth(0).locator('.no').boundingBox(), h2 = await page.locator('.th').nth(1).boundingBox(), first = (await proj()).tracks[0].id;
  await drag([h1.x + 8, h1.y + 40], [h1.x + 8, h2.y + h2.height - 6]); ok((await proj()).tracks[1].id === first, 'Spur ans Ende gezogen');
  ok(!errs.length, 'keine Skriptfehler ' + errs.slice(0, 3).join(' | '));
  await br.close(); be.stdin.end();
  console.log(fails ? `\n${fails} Fehler` : '\nAlle Tests bestanden'); process.exit(fails ? 1 : 0);
  function rowsEnd(q) { return q.tracks.length * 58 + 40; }
})().catch(e => { console.error(e); process.exit(2); });
