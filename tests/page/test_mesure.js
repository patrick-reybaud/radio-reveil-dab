// Mesure du retard et du volume par le micro (page.html, section « Enceinte ») sur des enregistrements
// fabriqués : ce que le micro d'un téléphone entendrait dans une pièce, à partir des vrais bips de la radio
// (bips.c, écrits en WAV par tests/duo/test_bips.c : le Makefile s'en charge).
//   node tests/page/test_mesure.js [--wav <fichier>]        MESURE=<fichier> : une autre analyse que celle de la page
const fs = require('fs'), path = require('path');
const page = fs.readFileSync(process.env.PAGE || path.join(__dirname, '../../esp32/main/page.html'), 'utf8');
const code = process.env.MESURE ? fs.readFileSync(process.env.MESURE, 'utf8') : page.slice(page.indexOf('// ==== mesure'), page.indexOf('// ==== fin mesure ===='));
const { mesurer, equilibre, niveaux, pas5, fourier, motif } = new Function(code + '\nreturn {mesurer,equilibre,niveaux,pas5,fourier,motif}')();

let graine = 1975;
const alea = () => (graine = (graine * 1103515245 + 12345) & 0x7fffffff, graine / 0x7fffffff * 2 - 1);
function lireWav(f) {
    const b = fs.readFileSync(f); let p = 12, fe = 0, voies = 1;
    while (b.toString('ascii', p, p + 4) !== 'data') { if (b.toString('ascii', p, p + 4) === 'fmt ') { voies = b.readUInt16LE(p + 10); fe = b.readUInt32LE(p + 12); } p += 8 + b.readUInt32LE(p + 4); }
    const n = Math.floor(b.readUInt32LE(p + 4) / 2 / voies), x = new Float32Array(n);
    for (let i = 0; i < n; i++) x[i] = b.readInt16LE(p + 8 + 2 * i * voies) / 32768;
    return { x, fe };
}
// Un cycle de 4 s à 48 kHz de chaque voie, tel que la radio le joue
const lire = f => { const { x, fe } = lireWav(path.join(__dirname, 'build', f)); if (fe !== 48000 || x.length !== 192000) throw new Error(f + ' : ' + fe + ' Hz, ' + x.length); return x; };
const src = { poste: lire('bips_poste.wav'), enceinte: lire('bips_enceinte.wav') };
const args = process.argv.slice(2);
// « --wav <fichier> » : écrit seulement un enregistrement de 24 s, pour l'essai dans un vrai navigateur (navigateur.js)
const wav = args[0] === '--wav' ? args[1] : null;
// Réponse d'une pièce : son direct, premiers échos, traîne qui décroît
function piece(fe, direct, echos, tr, traine) {
    const n = Math.round(tr * fe), h = new Float32Array(n);
    for (let i = Math.round(.004 * fe); i < n; i++) if (alea() > .9) h[i] = traine * alea() * Math.exp(-6.9 * i / n);
    h[0] = direct; for (const [ms, g] of echos) h[Math.round(ms * fe / 1000)] += g;
    return h;
}
function convoler(x, h) {
    const y = new Float32Array(x.length); const k = []; h.forEach((g, i) => { if (Math.abs(g) > 1e-4) k.push([i, g]); });
    for (const [d, g] of k) for (let i = d; i < x.length; i++) y[i] += g * x[i - d];
    return y;
}
/* c : {retard ms, gP, gE (gains), bruit, cycles, avant s, apres s, fe, ppm, hP, hE, saut: {cycle, ms}, glisse (ms par cycle), gigue (ms),
   avale (ms de son perdu après un silence), coupe: cycle, claquement} */
function micro(c) {
    const S = 48000, P = 4 * S, cyc = c.cycles || 5, n = Math.round((c.avant + cyc * 4 + c.apres) * S);
    const p = new Float32Array(n), e = new Float32Array(n), d0 = Math.round(c.avant * S);
    for (let k = 0; k < cyc; k++) {
        const de = Math.round((c.retard + (c.saut && k >= c.saut.cycle ? c.saut.ms : 0) + (c.glisse || 0) * k + (c.gigue || 0) * alea()) * S / 1000);
        const perdu = i => c.avale && (i < c.avale * 48 || i >= 105600 && i < 105600 + c.avale * 48);
        for (let i = 0; i < P; i++) {
            const a = d0 + k * P + i;
            if (a < n) p[a] += src.poste[i];
            if (a + de < n && !perdu(i) && !(c.coupe === k) && !(c.coupes && c.coupes.includes(k))) e[a + de] += src.enceinte[i];
        }
    }
    const hP = c.hP || piece(S, 1, [], .01, 0), hE = c.hE || piece(S, 1, [], .01, 0);
    const a = convoler(p, hP), b = convoler(e, hE), t = new Float32Array(n);
    for (let i = 0; i < n; i++) t[i] = c.gP * a[i] + c.gE * b[i];
    if (c.claquement) for (const s of c.claquement) for (let i = 0; i < 2000; i++) t[Math.round(s * S) + i] += .8 * alea() * Math.exp(-i / 400);
    // vers l'horloge du téléphone, bruit de la pièce et du micro, 16 bits
    const fe = c.fe || 48000, r = S / fe * (1 + (c.ppm || 0) * 1e-6), m = Math.floor((n - 2) / r), y = new Float32Array(m);
    let g = 0, h = 0;
    for (let i = 0; i < m; i++) {
        const q = i * r, j = Math.floor(q), f = q - j; g += .08 * (alea() - g); h = .5 * alea();
        y[i] = Math.round(Math.max(-1, Math.min(1, t[j] * (1 - f) + t[j + 1] * f + (c.bruit || 0) * (3 * g + h))) * 32767) / 32768;
    }
    return { y, fe };
}
let ko = 0, n = 0;
function essai(nom, c, attendu) {
    const { y, fe } = micro(c), t0 = Date.now(), r = mesurer(y, fe), ms = Date.now() - t0;
    let ok = true, dit = JSON.stringify(r, (k, v) => typeof v === 'number' ? Math.round(v * 100) / 100 : v);
    if (attendu.refus) ok = !!r.raison;
    else if (attendu.raison) ok = r.raison === attendu.raison;
    else {
        ok = !r.raison && Math.abs(r.retard - c.retard - (c.glisse || 0) * ((c.cycles || 5) - 1) / 2) <= (attendu.tol || 1);
        if (attendu.ecart !== undefined) ok = ok && r.ecart !== undefined && Math.abs(r.ecart - attendu.ecart) <= (attendu.tolE || .7);
        if (attendu.sansVolume) ok = ok && r.ecart === undefined;
        ok = ok && !!r.sature === !!attendu.sature && !!r.approche === !!attendu.approche;
    }
    n++; if (!ok) ko++;
    console.log((ok ? 'BON    ' : 'ÉCHEC  ') + nom + ' : ' + dit + ' (' + ms + ' ms)');
}
const db = x => Math.pow(10, x / 20), S = 48000;
const vif = () => piece(S, 1, [[3.1, .6], [7.3, .5], [11.9, -.45]], .5, .12), sourd = () => piece(S, 1, [[2.2, .3]], .2, .05);
if (wav) {
    const { y } = micro({ retard: 263, gP: .1, gE: .1 * db(4), bruit: .002, avant: 0, apres: 0, cycles: 6, hP: vif(), hE: sourd() });
    const b = Buffer.alloc(44 + 2 * 192000 * 6);
    b.write('RIFF'); b.writeUInt32LE(b.length - 8, 4); b.write('WAVEfmt ', 8); b.writeUInt32LE(16, 16); b.writeUInt16LE(1, 20); b.writeUInt16LE(1, 22);
    b.writeUInt32LE(48000, 24); b.writeUInt32LE(96000, 28); b.writeUInt16LE(2, 32); b.writeUInt16LE(16, 34); b.write('data', 36); b.writeUInt32LE(b.length - 44, 40);
    for (let i = 0; i < y.length; i++) b.writeInt16LE(Math.round(y[i] * 32767), 44 + 2 * i);
    fs.writeFileSync(wav, b);
    console.log('mesure de cet enregistrement : ' + JSON.stringify(mesurer(y, 48000)));
    process.exit(0);
}
{   // le bruit refait par la page est celui de la radio, à toutes les fréquences de micro
    const m = motif(48000); let a = 0, b = 0, c = 0;
    for (let i = 0; i < 24000; i++) { a += m[i] * src.poste[57600 + i]; b += m[i] ** 2; c += src.poste[57600 + i] ** 2; }
    n++; const q = a / Math.sqrt(b * c); if (!(q > .9999)) ko++;
    console.log((q > .9999 ? 'BON    ' : 'ÉCHEC  ') + 'le bruit de la radio, refait dans la page : ressemblance ' + q.toFixed(6));
}
const base = { retard: 350, gP: .1, gE: .1, bruit: .001, avant: 1.3, apres: 1.6 };
essai('silence, même force', base, { ecart: 0 });
for (const retard of [155, 183, 412.5, 640, 985]) essai('retard ' + retard + ' ms', { ...base, retard }, { ecart: 0 });
// --- Ce qui a mis la mesure en échec sur le poste (radio 0.18.1), chacun des trois donnait « Le poste a été entendu, mais pas l'enceinte »
for (const e of [12, 18, 24, 30, 36]) essai('poste ' + e + ' dB plus fort', { ...base, gE: .1 * db(-e) }, { ecart: e, tolE: 1 });
for (const glisse of [.4, 1, -2, 3]) essai('retard qui glisse de ' + glisse + ' ms à chaque cycle', { ...base, glisse, cycles: 5 }, { ecart: 0, tol: 2 });
for (const avale of [40, 80, 150, 250]) essai('enceinte qui avale ' + avale + ' ms après un silence, 15 dB plus faible', { ...base, avale, gE: .1 * db(-15) }, { ecart: 15, tolE: avale > 100 ? 4 : 1 });
essai('les trois ensemble', { ...base, avale: 80, glisse: 1, gE: .1 * db(-20), hP: vif(), hE: sourd() }, { tol: 2 });
essai('gigue de ±3 ms', { ...base, gigue: 3 }, { ecart: 0, tol: 4 });
// --- et la première étape, sur trois cycles seulement
for (const e of [-22, -10, 0, 10, 20]) essai('trois cycles, poste ' + e + ' dB plus fort', { ...base, cycles: 3, gP: e < 0 ? .1 * db(e) : .1, gE: e < 0 ? .1 : .1 * db(-e) }, { ecart: e, tolE: 1 });
essai('enceinte 6 dB plus forte', { ...base, gE: .1 * db(6) }, { ecart: -6 });
essai('enceinte 18 dB plus forte', { ...base, gP: .02, gE: .02 * db(18) }, { ecart: -18, tolE: 1.5 });
essai('pièce qui résonne', { ...base, hP: vif(), hE: sourd(), retard: 263 }, {});
essai('écho plus fort que le son direct (enceinte)', { ...base, hE: piece(S, .7, [[6, 1]], .3, .05), retard: 263 }, {});
essai('téléphone à 44,1 kHz', { ...base, fe: 44100, retard: 371 }, { ecart: 0 });
essai('téléphone à 16 kHz', { ...base, fe: 16000, retard: 371 }, { ecart: 0, tolE: 1 });
essai('horloges décalées de 100 ppm', { ...base, ppm: 100, retard: 371 }, { ecart: 0 });
essai('horloges décalées de -200 ppm, pièce vive', { ...base, ppm: -200, hP: vif(), hE: vif(), retard: 371 }, {});
essai('pièce bruyante', { ...base, bruit: .02, retard: 298 }, { ecart: 0 });
essai('très bruyante : les volumes à peu près', { ...base, bruit: .35, retard: 298 }, { approche: true, ecart: 0, tolE: 3 });
essai('bips si forts que le micro écrête : le retard, mais pas les volumes', { ...base, gP: 6, gE: 3, retard: 298 }, { sansVolume: true, sature: true });
essai('enceinte seule à écrêter', { ...base, gP: .5, gE: 6, retard: 298 }, { sansVolume: true, sature: true });
essai('forts, sans écrêter', { ...base, gP: .9, gE: .9, retard: 298 }, { ecart: 0 });
essai('claquements de porte', { ...base, claquement: [2.0, 5.55, 9.1, 13.4, 17.2], retard: 298 }, { ecart: 0, tolE: 1.2 });
essai("l'enceinte saute un cycle", { ...base, coupe: 2, retard: 298 }, { ecart: 0 });
essai('dernier cycle décalé de 40 ms', { ...base, saut: { cycle: 4, ms: 40 } }, {});
essai('retard qui change au milieu', { ...base, cycles: 6, saut: { cycle: 3, ms: 60 } }, { raison: 'instable' });
essai('retard qui change aux deux tiers', { ...base, cycles: 6, saut: { cycle: 4, ms: 60 } }, { raison: 'instable' });
essai('retard qui change après le premier tiers', { ...base, cycles: 6, saut: { cycle: 2, ms: -45 } }, { raison: 'instable' });
for (const coupes of [[1], [0, 3], [2, 5]]) essai("enceinte qui manque " + coupes.length + " cycle(s) sur 6", { ...base, cycles: 6, coupes, retard: 420 }, { ecart: 0, tolE: 1 });
essai('enceinte qui manque la moitié des cycles', { ...base, cycles: 6, coupes: [1, 3, 4], retard: 420 }, { refus: true });
essai('début et fin pris dans les bips', { ...base, cycles: 5, avant: 0, apres: 0, retard: 298 }, { ecart: 0 });
essai('démarrage lent : 5 s de silence avant', { ...base, avant: 5.2, retard: 298 }, { ecart: 0 });
for (const cycles of [3, 5]) {
    essai('enceinte muette, ' + cycles + ' cycles', { ...base, cycles, gE: 0 }, { raison: 'enceinte' });
    essai('enceinte muette, pièce bruyante, ' + cycles + ' cycles', { ...base, cycles, gE: 0, bruit: .03 }, { raison: 'enceinte' });
    essai('poste muet, ' + cycles + ' cycles', { ...base, cycles, gP: 0 }, { raison: 'poste' });
    essai('rien du tout, ' + cycles + ' cycles', { ...base, cycles, gP: 0, gE: 0 }, { raison: 'rien' });
}
essai('retard de 1,15 s', { ...base, retard: 1150 }, { raison: 'retard' });
essai('retard de 1,4 s', { ...base, retard: 1400 }, { refus: true });
// Impossible en Bluetooth (RETARD_MIN) : refusé, et non réglé à zéro
for (const retard of [0, 5, 87]) essai('retard impossible, ' + retard + ' ms', { ...base, retard }, { refus: true });
essai('trop court', { ...base, cycles: 1, avant: .5, apres: .5 }, { raison: 'court' });
// Pièces qui résonnent (traîne dense), l'un des deux plus fort au micro que l'autre : le reste du plus fort y ressemble
// assez à l'autre pour être pris pour lui. Jusqu'à 25 dB d'écart : toutes mesurées, aucune fausse.
{
    const P = 4 * S, NF = 1 << 18, F = fourier(NF), gauss = () => Math.sqrt(-2 * Math.log((alea() + 1) / 2 + 1e-9)) * Math.cos(Math.PI * alea());
    const spectre = x => { const a = new Float64Array(NF), b = new Float64Array(NF); a.set(x); F(a, b); return [a, b]; };
    const sources = [spectre(src.poste), spectre(src.enceinte)], bilan = { bonnes: 0, refusées: 0, fausses: 0 };
    const dans = ([a, b], tr, direct) => {
        const m = Math.round(tr * S), h = new Float64Array(NF); let e = 0;
        for (let i = 96; i < m; i++) { h[i] = gauss() * Math.exp(-6.9 * i / m); e += h[i] * h[i]; }
        const k = Math.sqrt(db(-2 * direct) / e); for (let i = 0; i < m; i++) h[i] *= k; h[0] = 1;
        const [c, d] = spectre(h), x = new Float64Array(NF), y = new Float64Array(NF);
        for (let i = 0; i < NF; i++) { x[i] = a[i] * c[i] - b[i] * d[i]; y[i] = a[i] * d[i] + b[i] * c[i]; }
        F(x, y, true); return x.map(v => v / NF);
    };
    for (let k = 0; k < 40; k++) {
        const retard = 410 + 190 * alea(), ecart = (alea() > 0 ? 1 : -1) * (15 + 10 * alea()), tr = .45 + .25 * alea(), direct = 1 + 7 * alea();
        const y = new Float32Array(Math.round(23 * S)), g = ecart > 0 ? [.1, .1 * db(-ecart)] : [.1 * db(ecart), .1];
        sources.forEach((x, q) => { const w = dans(x, tr, direct), d = Math.round((1.3 + q * retard / 1000) * S); for (let c = 0; c < 5; c++) for (let i = 0; i < NF && d + c * P + i < y.length; i++) y[d + c * P + i] += g[q] * w[i]; });
        for (let i = 0; i < y.length; i++) y[i] += .001 * gauss();
        const r = mesurer(y, S), faux = !r.raison && (Math.abs(r.retard - retard) > 6 || r.ecart !== undefined && Math.abs(r.ecart - ecart) > 3 * (Math.abs(ecart) > 22 ? 1.5 : 1));
        bilan[r.raison ? 'refusées' : faux ? 'fausses' : 'bonnes']++;
    }
    n++; const ok = !bilan.fausses && bilan.bonnes >= 36; if (!ok) ko++;
    console.log((ok ? 'BON    ' : 'ÉCHEC  ') + 'quarante pièces qui résonnent, volumes inégaux : ' + JSON.stringify(bilan));
}
const vaut = (quoi, x, a) => { n++; x = JSON.stringify(x); const ok = x === JSON.stringify(a); if (!ok) ko++; console.log((ok ? 'BON    ' : 'ÉCHEC  ') + quoi + ' → ' + x); };
vaut('équilibre : poste 4,3 dB plus fort', equilibre(4.3), { poste: -45, enceinte: 0, trop: false });
vaut('équilibre : enceinte 6,1 dB plus forte', equilibre(-6.1), { poste: 0, enceinte: -60, trop: false });
vaut('équilibre : pareils', equilibre(.1), { poste: 0, enceinte: 0, trop: false });
vaut('équilibre : 31 dB', equilibre(31), { poste: -250, enceinte: 0, trop: true });
vaut('niveaux : poste 20 dB plus fort, enceinte au maximum', niveaux(equilibre(20)), [-200, 0]);
vaut('niveaux : poste 5 dB plus fort', niveaux(equilibre(5)), [-120, -70]);
vaut('niveaux : enceinte 8 dB plus forte', niveaux(equilibre(-8)), [-120, -200]);
vaut('retards par pas de 5 ms', [352.4, 353, -3, 1012].map(pas5), [350, 355, 0, 1000]);
console.log('mesure : ' + n + ' essais, ' + ko + ' échec(s)');
process.exit(ko ? 1 : 0);
