// La section « Enceinte » dans un vrai Chrome sans fenêtre, face au faux poste : HTTPS, micro (remplacé par un
// enregistrement fabriqué), écoute, calcul, réglage rendu au poste. Puis la mesure entière face à une pièce simulée, qui rend au
// micro ce que chaque haut-parleur y donnerait au niveau que la page a demandé.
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
    const attendu = execFileSync('node', [path.join(__dirname, 'test_mesure.js'), '--wav', dir + '/micro.wav']).toString().trim(); console.log(attendu);
    const ecartFichier = JSON.parse(attendu.slice(attendu.indexOf('{'))).ecart;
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
        const faux = async () => (await fetch(`http://${HOTE}:${PORT}/faux`)).json(), bilans = async () => (await faux()).bilans;
        const finie = async (max, vus) => { for (let i = 0; i < max * 4 && await js('E.mesure'); i++) { if (vus) vus.add(await texte('e-phase')); await dors(250); } return texte('e-msg'); };
        const vus = new Set(), dit = await finie(60, vus), etapes = [...vus].filter(t => /^Étape /.test(t));
        verifie(etapes.some(t => /^Étape 1 sur 2, les volumes \(2 sur 3\) : le poste seul/.test(t)) && etapes.some(t => /^Étape 1 sur 2, les volumes \(3 sur 3\) : l'enceinte seule/.test(t)) && etapes.some(t => /^Étape 2 sur 2, la synchronisation \(4 sur 5\)/.test(t)) && await js("$('e-phase').hidden"),
            "chaque étape est annoncée, les volumes d'abord : " + etapes.length + ' textes');
        console.log('       « ' + dit.replace(/\n/g, ' / ') + ' »');
        verifie(/Synchronisation : l'enceinte joue 26[234] ms après/.test(dit) && /attend maintenant 265 ms/.test(dit), 'retard mesuré : 263 ms attendus');
        // l'enregistrement ne suit pas les niveaux demandés : la page y voit un écart de plus en plus grand, celui-là
        const demi = x => Math.round(2 * x) / 2, db = demi(ecartFichier + demi(ecartFichier + 10));
        verifie(new RegExp('^C.est réglé.*\\nVolumes : à signal égal, le poste est ' + String(db).replace('.', ',') + ' dB plus fort').test(dit), 'volumes comparés de nouveau à la seconde étape : ' + db + ' dB attendus');
        const b2 = (await bilans()).slice(-2);
        verifie(/^volumes bon retard=26\d.* ecart=-?\d.* cycles=[23] joues=[34] .*np=-200 ne=-100 crete=-\d+ fe=\d+ duree=1[34]$/.test(b2[0]) && /^synchro bon retard=26\d.* cycles=[45] joues=[56] .* duree=2[12]$/.test(b2[1]), 'bilans pour le journal : ' + b2.join(' | '));
        verifie(await js("E.et.retard===265 && E.et.mesure") && (await faux()).demandes.at(-1) === 'ESSAI 2', "retard donné au poste : 265 ms (pas de 5), puis l'essai à l'oreille");
        await vue('enceinte_reglee');
        await js("$('e-modes').children[2].click()"); await dors(700);
        verifie(await js('E.et.mode') === 2 && /placez l'enceinte à droite/.test(await texte('e-aide')), 'mode « Stéréo : poste à gauche » choisi');
        await js("$('e-plus').click()"); await dors(700);
        verifie(await js('E.et.retard') === 270 && await texte('o-retard') === '270 ms', 'retard ajusté à la main : 270 ms');
        await js("$('e-go').click()"); await dors(2500); await js("$('e-stop').click()"); await dors(900);
        verifie(/arrêtée/.test(await texte('e-msg')) && await js('E.et.phase') === 1 && !await js('E.mesure'), 'mesure arrêtée : les bips aussi');
        verifie((await bilans()).at(-1) === 'arret', 'bilan : mesure arrêtée');
        // Bips d'essai à la main
        await js("$('e-essai').click()"); await dors(600);
        verifie((await faux()).demandes.at(-1) === 'ESSAI 30' && await texte('e-essai') === 'Arrêter les bips' && !await js("$('e-retard').disabled"), "bips d'essai : ils jouent, et les curseurs restent libres");
        await vue('enceinte_essai');
        await js("$('e-essai').click()"); await dors(600);
        verifie(await texte('e-essai') === "Bips d'essai" && await js('E.et.phase') === 1, "bips d'essai arrêtés");

        // La mesure entière, face à une pièce : a, de combien le poste y est plus fort que l'enceinte à signal égal (dB) ; retard, glissement
        // à chaque cycle, son avalé après un silence (ms) ; fond, le bruit de la pièce ; saute, le retard change à chaque cycle
        await js(`window.piece={};micro=async()=>{let n=0;return{fe:48000,gain:false,fermer(){},vider(){n=Date.now()},son(){
            const S=48000,P=4*S,m=motif(S),q=window.piece,N=Math.round((Date.now()-n)/1000*S),y=new Float32Array(N),t0=Math.round(.3*S),g=[.16*10**(E.et.np/200),.16*10**((E.et.ne-10*q.a)/200)];
            for(let c=0;c<12;c++)for(let i=0;i<24000;i++){const p=t0+c*P+57600+i,e=t0+c*P+105600+Math.round((q.retard+(q.glisse||0)*c+(q.saute?(c*137)%400:0))*48)+i;
              if(p<N)y[p]+=g[0]*m[i];if(e<N&&!q.muette&&i>=(q.avale||0)*48)y[e]+=g[1]*m[23999-i]}
            for(let i=0;i<N;i++)y[i]+=(q.fond||.0002)*(Math.random()+Math.random()-1);return y}}}`);
        const mesure = async (nom, q, attendu, notes) => {
            await js(`window.piece=${JSON.stringify(q)};$('e-go').click()`); await dors(1500); const dit = await finie(100), f = await faux();
            verifie(attendu(dit, f), nom + ' : « ' + dit.replace(/\n/g, ' / ') + ' »'); if (notes) console.log('       ' + f.demandes.slice(-notes).join(' ; ')); };
        // le poste du 27/12/2026 : une petite enceinte, bien plus faible, qui se coupe pendant les silences, et dont le retard glisse
        await mesure('petite enceinte, 21 dB plus faible', { a: 21, retard: 333, avale: 80, glisse: .6 }, (d, f) => /^C'est réglé/.test(d) && /le poste est 21 dB plus fort/.test(d) && /attend maintenant 33[05] ms/.test(d) &&
            f.demandes.slice(-3).join() === 'BIPS 6 -200 -100,BIPS 8 -210 0,ESSAI 2', 3);
        verifie(await js("E.et.poste===-210&&E.et.enceinte===0&&E.et.mesure&&$('e-diag').hidden"), 'ces réglages sont ceux du poste');
        await vue('enceinte_petite');
        await mesure('enceinte 9 dB plus forte', { a: -9, retard: 210 }, (d, f) => /l'enceinte est 9 dB plus forte/.test(d) && /attend maintenant 210 ms/.test(d) && f.demandes.at(-2) === 'BIPS 8 -120 -210', 3);
        await mesure('enceinte si faible qu’il faut la monter', { a: 22, retard: 420, fond: .08 }, (d, f) => /^C'est réglé/.test(d) && /le poste est 2[0-4](,5)? dB plus fort/.test(d) && /attend maintenant 420 ms/.test(d) && f.demandes.some(x => /^BIPS 6 -(200|60) 0$/.test(x)), 4);
        await mesure('retard qui saute sans cesse', { a: 15, retard: 300, saute: true }, (d, f) => /^Volumes : à signal égal, le poste est 15 dB plus fort.*C'est gardé\.\nLa synchronisation, elle, n'est pas réglée/.test(d), 3);
        verifie(await js("E.et.poste===-150&&E.et.retard===420&&E.et.phase===1&&!$('e-diag').hidden"), 'les volumes sont gardés, le retard d’avant aussi, les bips sont arrêtés');
        await vue('enceinte_moitie');
        await mesure('enceinte muette', { a: 0, retard: 300, muette: true }, (d, f) => /^Rien n'a été réglé. Le poste a été entendu, mais pas l'enceinte, qui jouait/.test(d) && f.demandes.slice(-3, -1).join() === 'BIPS 6 -200 -100,BIPS 6 -200 0', 3);
        await js("window.garde=null;URL.createObjectURL=b=>{window.garde=b;return'blob:x'};HTMLAnchorElement.prototype.click=function(){window.garde.nom=this.download};$('e-wav').click()");
        verifie(await js("(async()=>{const v=new DataView(await garde.arrayBuffer());return garde.nom=='mesure-enceinte.wav'&&v.getUint32(24,true)==16000&&v.getUint32(40,true)==garde.size-44&&garde.size>16000*2*12})()"), "l'enregistrement de cet échec peut être gardé, en WAV");
        // ni poste ni enceinte au micro : rien n'est réglé, et la page le dit
        await js("micro=async()=>({fe:48000,gain:false,fermer(){},vider(){},son:()=>new Float32Array(48000*14).map(()=>.001*(Math.random()-.5))})");
        await js("$('e-go').click()"); await dors(1500); const rien = await finie(60);
        verifie(/^Rien n'a été réglé. Ni le poste/.test(rien) && await js('E.et.retard') === 420 && /^volumes rien netP=\d/.test((await bilans()).at(-1)), 'silence : rien de réglé, dit et noté (' + (await bilans()).at(-1) + ')');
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
