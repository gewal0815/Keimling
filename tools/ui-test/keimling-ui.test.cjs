// Klick-Test für ein Lied auf den Ästen: ui/index.html in Chromium gegen das echte Instrument (studio_bridge keimling).
//   node tools/ui-test/keimling-ui.test.cjs <studio_bridge> <ordner mit getrennten Spuren> [Ordner für Bilder]
// Die Spuren heißen z. B. "Bass.wav", "Pad.wav", "Drums.wav". Braucht playwright, unter Linux xvfb-run.
const { chromium } = require('playwright'), { spawn } = require('child_process'), path = require('path'), fs = require('fs'), rl = require('readline');
const [bin, stems, shots] = process.argv.slice(2);
let fails = 0;
const ok = (c, m) => { console.log((c ? 'ok: ' : 'FEHLER: ') + m); if (!c) fails++; };
(async () => {
  const be = spawn(bin, ['keimling'], { stdio: ['pipe', 'pipe', 'inherit'] }), wait = new Map(); let id = 0;
  rl.createInterface({ input: be.stdout }).on('line', l => { let m; try { m = JSON.parse(l); } catch (e) { return; } wait.get(m.id)?.(m.r); wait.delete(m.id); });
  const call = (name, args) => new Promise(r => { wait.set(++id, r); be.stdin.write(JSON.stringify({ id, name, args: args || {} }) + '\n'); });
  const files = fs.readdirSync(stems).filter(f => /\.(wav|mp3|flac)$/i.test(f)).map(f => path.resolve(stems, f));
  const br = await chromium.launch({ ignoreDefaultArgs: ['--hide-scrollbars'] }), page = await br.newPage({ viewport: { width: 1180, height: 780 }, deviceScaleFactor: 2 }), errs = [];
  page.setDefaultTimeout(4000);
  page.on('pageerror', e => errs.push(e.message)); page.on('console', m => m.type() === 'error' && errs.push(m.text()));
  await page.exposeFunction('__be', (n, a) => n === 'song.import' ? call(n, { paths: files }) : call(n, a));   // statt des Dateifensters
  await page.addInitScript(() => {
    const L = {}, fire = (n, x) => (L[n] || []).forEach(f => f(x));
    window.__JUCE__ = { backend: { addEventListener: (n, f) => (L[n] ??= []).push(f), emitEvent: async (_, p) => fire('__juce__complete', { promiseId: p.resultId, result: await window.__be(p.params[0], p.params[1]) }) } };
    let v = -1, h = -1;
    (async function tick() { const t = await window.__be('tick', {}); if (t.v !== v) { v = t.v; fire('state', await window.__be('state', {})); } if (t.h !== h) { h = t.h; fire('harmony', await window.__be('h.state', {})); } fire('pos', t.pos); setTimeout(tick, 60); })();
  });
  await page.goto('file://' + path.resolve(__dirname, '../../plugin/ui/index.html'));
  const pause = ms => page.waitForTimeout(ms), shot = n => shots && page.screenshot({ path: path.join(shots, n + '.png') });
  const song = async () => (await call('song.state'));
  await page.waitForSelector('#songb');
  ok(await page.locator('#songb').innerText() === 'Lied laden', 'Knopf „Lied laden“ auf der Pflanze');
  const g = await page.locator('#gc').boundingBox();
  await page.mouse.click(g.x + g.width * .75, g.y + g.height * .4, { button: 'right' });
  ok(await page.locator('#pop.open').innerText().then(t => t.includes('Datei wählen')), 'Rechtsklick ohne Lied bietet das Laden an');
  await shot('1-lied-laden');
  await page.click('#pop button.pri'); await pause(150);
  await shot('2-import');
  await page.waitForFunction(() => document.querySelector('#songb')?.innerText === 'Lied', null, { timeout: 120000 }); await pause(1500);
  let s = await song();
  ok(s.uuid && s.ast.filter(a => a.snippet).length >= 5, 'Lied geladen, Äste tragen Schnipsel');
  await pause(3500); await shot('3-pflanze');

  // Wo ein Ast liegt, rechnet der Test wie die Seite.
  const br0 = (await call('branches')).branches, R = Math.min(g.width * .5 - 86, g.height * .5 - 58), cx = g.x + g.width / 2, cy = g.y + g.height / 2 - 8;
  const at = (b, t) => { const B = br0[b], r = .3 + .7 * t, a = B.a0 + B.curl * r + Math.sin(r * 5 + B.ph) * .08 * r; return [cx + Math.cos(a) * r * R, cy + Math.sin(a) * r * R]; };
  const b = s.ast.findIndex(a => a.role === 1), t0 = s.ast[b].t;
  await page.mouse.move(...at(b, t0)); await page.mouse.down(); await page.mouse.move(...at(b, .4)); await pause(60); await page.mouse.move(...at(b, .8)); await pause(60); await page.mouse.up(); await pause(250);
  s = await song(); ok(Math.abs(s.ast[b].t - .8) < .06, 'Raute nach außen ziehen kreuzt (' + s.ast[b].t + ')');
  await page.click('#undo'); await pause(300);
  ok(Math.abs((await song()).ast[b].t - t0) < .01 && (await call('h.state')).layers[0].startsWith('ast:1:'), 'Ziehen ist ein Schritt für Rückgängig');

  await page.mouse.click(...at(b, .6), { button: 'right' }); await page.waitForSelector('.sn button'); await pause(150);
  ok(await page.locator('#pop h3').innerText().then(t => t.startsWith('Ast ' + (b + 1) + ' · Akkorde')), 'Rechtsklick zeigt die Übersicht des Astes');
  ok(await page.locator('.sn button').count() === s.roles[1].n && await page.locator('.sn button.cur').count() === 1, 'alle Schnipsel der Rolle, der gewählte ist markiert');
  await shot('4-uebersicht');
  await page.locator('.sn button').nth(1).click(); await pause(300);
  ok((await song()).ast[b].snippet !== s.ast[b].snippet, 'Klick setzt einen anderen Schnipsel');
  await page.locator('.tabs2 button').nth(3).click(); await pause(200); await page.locator('.sn button').first().click(); await pause(300);
  ok((await song()).ast[b].role === 3, 'auch einer anderen Rolle');
  await page.locator('.xs input').fill('1'); await pause(200);
  ok((await song()).ast[b].t === 1, 'Regler auf 100 % gekreuzt');
  await page.locator('#pop .ck input').click(); await pause(200);
  ok((await song()).ast[b].on === false, '„Spielt mit“ aus');
  await page.locator('#pop button', { hasText: 'Pad' }).last().click(); await pause(300);
  ok((await call('h.state')).layers[1].startsWith('ast:' + (b + 1)), 'Pad nimmt diesen Ast als Klang');
  await shot('5-gekreuzt');
  await page.keyboard.press('Escape');

  await page.click('#songb'); await pause(300);
  ok(await page.locator('.al').count() === 7, 'Lied-Fenster zeigt alle sieben Äste');
  await shot('6-lied-fenster');
  await page.keyboard.press('Escape');
  await page.click('#playb'); await pause(2500);
  ok((await call('tick')).level > .02, 'spielt hörbar');
  await shot('7-spielt'); await page.click('#mode [data-m=akk]'); await pause(400); await shot('8-akkorde'); await page.click('#mode [data-m=plt]');
  await page.click('#regrow'); await pause(900);
  ok((await song()).ast.some((a, i) => a.partner !== s.ast[i].partner || a.twist !== s.ast[i].twist), '„Neue Äste“ kreuzt anders');
  await page.click('#playb');
  await page.click('#songb'); await page.locator('#pop button', { hasText: 'Lied entfernen' }).click(); await pause(300);
  ok(!(await song()).uuid && await page.locator('#songb').innerText() === 'Lied laden', 'Lied entfernt');
  await page.click('#songb'); await pause(200); await page.locator('#pop .it').first().click(); await pause(900);
  ok((await song()).uuid === s.uuid, 'schon zerlegtes Lied wieder geladen');
  for (const [w, h] of [[900, 620], [1500, 950]]) { await page.setViewportSize({ width: w, height: h }); await pause(500); await shot('9-' + w); ok(await page.evaluate(() => document.documentElement.scrollWidth <= innerWidth), 'passt in ' + w + ' × ' + h); }
  // Lange Schleife: der Rollbalken der Akkordzeile löste früher eine Fehlermeldung über der Kopfzeile aus.
  await page.setViewportSize({ width: 1180, height: 780 });
  await page.evaluate(() => { window.__ro = 0; addEventListener('error', e => { if (/ResizeObserver/.test(e.message)) window.__ro++; }); const b = document.getElementById('bars'); b.value = 24; b.dispatchEvent(new Event('change')); });
  await pause(500);
  for (const m of ['akk', 'plt', 'akk']) { await page.click(`#mode [data-m=${m}]`); await pause(200); for (const w of [1000, 1400, 1180]) { await page.setViewportSize({ width: w, height: 780 }); await pause(60); } }
  ok(await page.evaluate(() => window.__ro === 0 && getComputedStyle(document.getElementById('err')).display === 'none'), 'lange Schleife ohne ResizeObserver-Meldung');
  // Rechtsklick auf „Neue Variation“: jede Auswahl wirkt sofort
  const chords = async () => (await call('h.chords', { s: (await call('h.state')).stage })).chords;
  const ones = c => c.filter(x => x[4] === 0).map(x => x[2]).join(' ');
  await page.click('#var', { button: 'right' }); await pause(400);
  ok(await page.locator('#pop h3', { hasText: 'Neue Variation' }).isVisible(), 'Dialog hinter „Neue Variation“');
  const base = ones(await chords());
  for (const t of ['1/2', '1/4', '1/8', '1/16']) {
    const was = JSON.stringify(await chords()); await page.locator('#pop .seg button', { hasText: new RegExp('^' + t + '$') }).click(); await pause(300);
    const c = await chords(); ok(JSON.stringify(c) !== was && c.some(x => x[4] > 0) && ones(c) === base, 'Akkordwechsel ' + t + ', Grundakkorde bleiben');
  }
  await page.locator('#pop select[aria-label=Quantisieren]').selectOption({ label: '1/128' }); await pause(200);
  ok((await call('h.info')).quantize[(await call('h.state')).quantize] === '1/128', 'Quantisieren 1/128');
  await page.locator('#pop select[aria-label=Vorlage]').selectOption({ label: 'Uplifting' }); await pause(300);
  ok((await call('h.state')).turns === 4 && ones(await chords()) !== base, 'Vorlage spielt sofort');
  await shot('11-variation'); await page.keyboard.press('Escape');
  // Spuren, Phasen, Ansicht, Markieren, Node-Fenster
  const state = () => call('h.state'), btn = (box, t) => page.locator(box + ' button', { hasText: t }).first();
  await btn('#picks', '+ Spur').click(); for (let i = 0; i < 4; i++) { await btn('#pop', 'Hinzufügen').click(); await pause(250); }
  let h = await state(); ok(h.voices.every(v => v.on) && h.kick.on, 'vier Spuren dazu'); await page.keyboard.press('Escape');
  ok(h.drums.every(d => d.on), 'Schlagzeug kommt mit Hi-Hat, Shaker und Clap');
  await page.locator('#gset .chip', { hasText: 'Clap' }).click(); await pause(250); ok(!(await state()).drums[2].on, 'Clap ausgeschaltet');
  await page.locator('#gtabs button', { hasText: 'Bass' }).click(); await pause(150);
  await page.locator('#gset select[aria-label="Bass Sequenz"]').selectOption('roll'); await pause(250); ok((await state()).sequences[0] === 'roll', 'Sequenz für den Bass');
  await btn('#gset', 'Züchten').click(); await pause(250); ok((await state()).sequences[0].startsWith('grown:'), 'Sequenz gezüchtet');
  await page.locator('#stages [data-i="3"]').click({ button: 'right' }); await btn('#pop', 'Kick').click(); await pause(250);
  h = await state(); ok(!(h.stages[3].drums & 1) && (h.stages[3].lanes >> 6 & 1), 'Rechtsklick auf Wuchern: Kick aus, Hi-Hat bleibt'); await page.keyboard.press('Escape');
  await page.click('#wild'); await pause(250); ok((await state()).wild && await page.locator('#path button').count() > 4, 'Phasen würfeln'); await page.click('#tame');
  const lens = JSON.stringify((await state()).stages.map(x => x.lengthBars)), barsNow = (await state()).loopBars;
  for (const [v, n] of [[4, 4], [8, 8], [16, 16], [32, 24], [0, 24]]) {
    await page.click(`#barq [data-v="${v}"]`); await pause(80);
    ok(Math.abs(await page.evaluate(() => 24 * document.querySelector('#lane').clientWidth / document.querySelector('#tiles').offsetWidth) - n) < .1, 'Ansicht ' + (v || 'Alle'));
  }
  ok((await state()).loopBars === barsNow && JSON.stringify((await state()).stages.map(x => x.lengthBars)) === lens, 'Ansicht ändert weder Takte noch Phasen');
  await page.click('#barq [data-v="8"]'); await pause(100);
  const tile = i => page.locator('#tiles .tile').nth(i);
  await tile(0).click(); await tile(2).click({ modifiers: ['Control'] }); await tile(2).click({ button: 'right' }); await pause(300);
  await page.locator('#pop .cg').first().locator('button').first().click(); await pause(500);
  h = await state(); ok(h.fixed >= 2 && h.ask && await page.locator('#ask').isVisible(), 'zwei Akkorde geändert, Keimling fragt'); await page.keyboard.press('Escape');
  await btn('#ask', 'Später').click(); await pause(200); ok(!(await page.locator('#ask').isVisible()), 'Später');
  await tile(3).dblclick(); await page.waitForSelector('.idea'); await shot('12-node');
  await page.locator('.idea').nth(1).click(); await pause(500); ok((await page.locator('#nplay').innerText()).includes('Stopp'), 'Beispiel spielt gleich vor'); await page.click('#nplay');
  const hands = (await state()).hand; await page.locator('#nside .chip', { hasText: 'Melodie' }).click(); const nb = await page.locator('#nroll').boundingBox();
  await page.mouse.dblclick(nb.x + nb.width * .5, nb.y + 60); await pause(400); await page.keyboard.press('Control+z'); await pause(300); await page.keyboard.press('Control+y'); await pause(300);
  ok((await state()).hand === hands, 'Entwurf ändert noch nichts'); await page.click('#ntake'); await pause(400);
  ok((await state()).hand > hands, 'Übernehmen'); await page.click('#undo'); await pause(300); ok((await state()).hand === hands, 'ein Schritt zurück');
  ok(!errs.length, 'keine Fehler auf der Seite ' + errs.join(' | '));
  await page.evaluate(() => { setTimeout(() => { throw new Error('Probe'); }); }); await page.waitForSelector('#err', { state: 'visible' });
  const e = await page.locator('#err').boundingBox();
  ok(e.x + e.width > 1180 - 20 && e.y + e.height > 780 - 20 && e.y > 400, 'ein echter Fehler steht unten rechts');
  await shot('10-fehler'); await page.click('#err'); ok(!(await page.locator('#err').isVisible()), 'Klick schließt ihn');
  console.log(fails ? fails + ' Fehler' : 'Alle Tests bestanden');
  await br.close(); be.stdin.end(); setTimeout(() => process.exit(fails ? 1 : 0), 500);
})().catch(e => { console.error(e); process.exit(1); });
