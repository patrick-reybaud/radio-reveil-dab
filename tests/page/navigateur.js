// La section « Enceinte » dans un vrai Chrome sans fenêtre, face au faux poste : HTTPS, micro (remplacé par un
// enregistrement fabriqué), écoute, calcul, réglage rendu au poste.
//   node tests/page/navigateur.js [dossier des captures]        CHROME=<chemin> si Chrome est ailleurs
const { spawn, execFileSync } = require('child_process'), fs = require('fs'), os = require('os'), path = require('path');
const CHROME = process.env.CHROME || '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome';
const PORT = 8079, DEBUG = 9333, dir = fs.mkdtempSync(path.join(os.tmpdir(), 'tuner-')), vues = process.argv[2];
// L'adresse du Mac sur son réseau : à 127.0.0.1, le navigateur prête le micro même en clair
const HOTE = Object.values(os.networkInterfaces()).flat().find(a => a.family === 'IPv4' && !a.internal)?.address || '127.0.0.1';
const dors = ms => new Promise(r => setTimeout(r, ms));
let ko = 0;
const verifie = (ok, quoi) => { console.log((ok ? 'BON    ' : 'ÉCHEC  ') + quoi); if (!ok) ko++; };
(async () => {
    console.log(execFileSync('node', [path.join(__dirname, 'test_mesure.js'), '--wav', dir + '/micro.wav']).toString().trim());
    const poste = spawn('python3', [path.join(__dirname, 'faux_poste.py'), PORT], { env: { ...process.env, FAUX_SILENCE: 1, FAUX_ADRESSE: HOTE }, stdio: 'ignore' });
    const chrome = spawn(CHROME, ['--headless=new', '--no-first-run', '--user-data-dir=' + dir + '/profil', '--remote-debugging-port=' + DEBUG,
        '--window-size=420,1500', '--use-fake-device-for-media-stream', '--use-fake-ui-for-media-stream', '--ignore-certificate-errors',
        '--disable-features=AudioServiceSandbox',      // sans quoi le micro simulé ne peut pas lire son fichier
        '--use-file-for-fake-audio-capture=' + dir + '/micro.wav', 'about:blank'], { stdio: 'ignore' });
    try {
        let cible;
        for (let i = 0; i < 60 && !cible; i++) { await dors(250); try { cible = (await (await fetch('http://127.0.0.1:' + DEBUG + '/json')).json()).find(t => t.type === 'page'); } catch (e) { } }
        const ws = new WebSocket(cible.webSocketDebuggerUrl); await new Promise(r => ws.onopen = r);
        let id = 0; const attente = {}, erreurs = [];
        ws.onmessage = m => { const d = JSON.parse(m.data); if (d.id) attente[d.id](d); else if (d.method === 'Runtime.exceptionThrown') erreurs.push(d.params.exceptionDetails.exception?.description || d.params.exceptionDetails.text); };
        const cdp = (method, params = {}) => new Promise(r => { attente[++id] = r; ws.send(JSON.stringify({ id, method, params })); });
        const js = async (expression) => (await cdp('Runtime.evaluate', { expression, awaitPromise: true, returnByValue: true, userGesture: true })).result.result.value;
        const vue = async nom => { if (vues) fs.writeFileSync(path.join(vues, nom + '.png'), Buffer.from((await cdp('Page.captureScreenshot')).result.data, 'base64')); };
        const texte = i => js(`document.getElementById('${i}').textContent`);
        await cdp('Runtime.enable'); await cdp('Page.enable');
        await cdp('Emulation.setDeviceMetricsOverride', { width: 390, height: 1450, deviceScaleFactor: 1, mobile: true });

        // 1. en clair, à une adresse qui n'est pas celle de la machine même : pas de micro, le bouton mène à la page sécurisée
        await cdp('Page.navigate', { url: `http://${HOTE}:${PORT}/#enceinte` }); await dors(2500);
        if (HOTE !== '127.0.0.1') {
            verifie(!await js('isSecureContext') && await texte('e-go') === 'Ouvrir la page sécurisée' && await js("!$('e-secu').hidden"), "en clair : le bouton mène à la page sécurisée, et l'avertissement est annoncé");
            await vue('enceinte_en_clair');
        }
        await js("$('e-go').click()"); await dors(HOTE === '127.0.0.1' ? 0 : 3000);
        if (HOTE === '127.0.0.1') { await cdp('Page.navigate', { url: `https://${HOTE}:${PORT}/#enceinte` }); await dors(2500); }

        // 2. en HTTPS
        verifie(await js('isSecureContext && location.protocol+location.hash') === 'https:#enceinte', 'page reçue en HTTPS, sur le même port, à la même section');
        verifie(/Enceinte reliée/.test(await texte('p-enc')) && /Pas encore mesurée/.test(await texte('p-enc2')) && /au maximum/.test(await texte('p-enc3')), "l'état de l'enceinte : " + await texte('p-enc') + ', ' + await texte('p-enc2') + ', ' + await texte('p-enc3'));
        verifie(await texte('e-go') === 'Écouter et régler' && !await js("$('e-go').disabled"), 'le bouton de mesure est prêt');
        await vue('enceinte_prete');
        await js("$('e-go').click()"); await dors(6000);
        verifie(/Écoute en cours/.test(await texte('e-msg')), 'écoute en cours'); await vue('enceinte_ecoute');
        const vus = new Set();
        for (let i = 0; i < 160 && await js('E.mesure'); i++) { vus.add(await texte('e-phase')); await dors(250); }
        const etapes = [...vus].filter(t => /^Mesure /.test(t));
        verifie(etapes.some(t => /^Mesure 3 sur 6 : synchronisation/.test(t)) && etapes.some(t => /^Mesure 4 sur 6 : volume, le poste/.test(t)) && etapes.some(t => /^Mesure 5 sur 6 : volume, l'enceinte/.test(t)) && await js("$('e-phase').hidden"),
            'chaque étape est annoncée : ' + etapes.slice(0, 3).join(' ; '));
        const dit = await texte('e-msg'); console.log('       « ' + dit.replace(/\n/g, ' / ') + ' »');
        verifie(/Synchronisation : l'enceinte joue 26[234] ms après/.test(dit) && /attend maintenant 265 ms/.test(dit), 'retard mesuré : 263 ms attendus');
        verifie(/Volume : l'enceinte est (1|1,\d) dB plus forte que le poste. Elle est baissée de 1/.test(dit), "volume mesuré : enceinte 1,1 dB plus forte (sa pièce compte)");
        const bilans = async () => (await (await fetch(`http://${HOTE}:${PORT}/faux`)).json()).bilans;
        verifie(/^bon retard=26\d(\.\d)? jeu=.* ecart=-1.* cycles=[56] netP=\d+.* crete=-\d+ fe=\d+ duree=2[5-9]$/.test((await bilans()).at(-1)), 'bilan pour le journal : ' + (await bilans()).at(-1));
        verifie(await js("E.et.retard===265 && E.et.mesure && E.et.phase===1 || E.et.phase===2 && E.et.retard===265"), 'retard donné au poste : 265 ms (pas de 5)');
        await vue('enceinte_reglee');
        await js("$('e-modes').children[2].click()"); await dors(700);
        verifie(await js('E.et.mode') === 2 && /placez l'enceinte à droite/.test(await texte('e-aide')), 'mode « Stéréo : poste à gauche » choisi');
        await js("$('e-plus').click()"); await dors(700);
        verifie(await js('E.et.retard') === 270 && await texte('o-retard') === '270 ms', 'retard ajusté à la main : 270 ms');
        await js("$('e-go').click()"); await dors(2500); await js("$('e-stop').click()"); await dors(900);
        verifie(/arrêtée/.test(await texte('e-msg')) && await js('E.et.phase') === 1 && !await js('E.mesure'), 'mesure arrêtée : les bips aussi');
        verifie((await bilans()).at(-1) === 'arret', 'bilan : mesure arrêtée');
        // ni poste ni enceinte au micro : rien n'est réglé, et la page le dit
        await js("micro=async()=>({fe:48000,gain:false,fermer(){},son:()=>new Float32Array(48000*27).map(()=>.001*(Math.random()-.5))})");
        await js("$('e-go').click()"); await dors(2000); for (let i = 0; i < 80 && await js('E.mesure'); i++) await dors(500);
        verifie(/^Rien n'a été réglé. Ni le poste/.test(await texte('e-msg')) && await js('E.et.retard') === 270 && /^rien netP=\d/.test((await bilans()).at(-1)), 'silence : rien de réglé, dit et noté (' + (await bilans()).at(-1) + ')');
        await js("micro=async()=>{throw Object.assign(new Error('x'),{name:'NotAllowedError'})}");
        await js("$('e-go').click()"); await dors(1000);
        verifie(/Rien n'a été réglé. Le micro a été refusé/.test(await texte('e-msg')) && /^erreur Le micro a ete refuse/.test((await bilans()).at(-1)), 'micro refusé : dit et noté');
        for (const [v, t] of [[-2, /ne se règle pas/], [60, /: 47 %/], [-1, null]]) {
            await fetch(`http://${HOTE}:${PORT}/faux?propre=${v}`, { method: 'POST' }); await js("synchro('ETAT')"); await dors(300);
            verifie(t ? t.test(await texte('p-enc3')) && !await js("$('p-enc3').hidden") : await js("$('p-enc3').hidden"), 'volume propre ' + v + ' : ' + (t ? await texte('p-enc3') : 'rien à dire'));
        }
        await fetch(`http://${HOTE}:${PORT}/faux?enceinte=0`, { method: 'POST' }); await dors(5000);
        verifie(/Aucune enceinte/.test(await texte('p-enc')) && await js("$('e-go').disabled && $('e-retard').disabled"), 'enceinte détachée : dit, et rien à régler');
        await vue('enceinte_absente');
        await js("location.hash='bugs'"); await dors(1500);
        verifie(await js("$('bug-secu').hidden"), 'section Bugs : plus de renvoi vers la page sécurisée quand on y est');
        verifie(!erreurs.length, 'aucune erreur de script' + (erreurs.length ? ' : ' + erreurs.join(' | ') : ''));
        ws.close();
    } finally { chrome.kill(); poste.kill(); await dors(500); fs.rmSync(dir, { recursive: true, force: true, maxRetries: 5 }); }
    console.log('navigateur : ' + ko + ' échec(s)'); process.exit(ko ? 1 : 0);
})().catch(e => { console.log('ÉCHEC  ' + (e.stack || e)); process.exit(1); });
