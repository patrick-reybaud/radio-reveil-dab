// La section « Télécommande » dans un vrai Chrome sans fenêtre, face au faux poste : ce que montre le poste,
// les ordres qui partent, la liste qui se relit, et ce que la page ne fait pas (interroger sans fin).
//   node tests/page/telecommande.js [dossier des captures]        CHROME=<chemin> si Chrome est ailleurs
const { spawn } = require('child_process'), fs = require('fs'), os = require('os'), path = require('path');
const CHROME = process.env.CHROME || '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome';
const PORT = 8081, DEBUG = 9334, dir = fs.mkdtempSync(path.join(os.tmpdir(), 'tuner-')), vues = process.argv[2];
const A = `http://127.0.0.1:${PORT}`;
const dors = ms => new Promise(r => setTimeout(r, ms));
let ko = 0;
const verifie = (ok, quoi) => { console.log((ok ? 'BON    ' : 'ÉCHEC  ') + quoi); if (!ok) ko++; };
(async () => {
    const poste = spawn('python3', [path.join(__dirname, 'faux_poste.py'), PORT], { env: { ...process.env, FAUX_SILENCE: 1 }, stdio: 'ignore' });
    const chrome = spawn(CHROME, ['--headless=new', '--no-first-run', '--user-data-dir=' + dir + '/profil', '--remote-debugging-port=' + DEBUG,
        '--window-size=420,1500', 'about:blank'], { stdio: 'ignore' });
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
        const faux = async (q) => (await fetch(A + '/faux' + (q ? '?' + q : ''), { method: q ? 'POST' : 'GET' })).json();
        const tel = async () => (await faux()).tel;
        // attend qu'une condition de la page soit vraie, trois secondes au plus
        const jusqua = async (expr) => { for (let i = 0; i < 30; i++) { if (await js(expr)) return true; await dors(100); } return false; };
        const bouton = (zone, nom) => `[...$('${zone}').children].find(b=>b.textContent.includes(${JSON.stringify(nom)}))`;
        await cdp('Runtime.enable'); await cdp('Page.enable');
        await cdp('Emulation.setDeviceMetricsOverride', { width: 390, height: 1700, deviceScaleFactor: 1, mobile: true });

        // 1. ce que montre le poste
        await cdp('Page.navigate', { url: A + '/#telecommande' }); await dors(2500);
        verifie(await texte('p-tel') === 'En marche' && await texte('tc-nom') === 'FRANCE INTER' && await texte('tc-src') === 'DAB+',
            'état : ' + await texte('p-tel') + ', ' + await texte('tc-nom') + ', ' + await texte('tc-src'));
        verifie(/^Le 7\/9\.30 avec les invités.*8 heures$/.test(await texte('tc-txt')), 'le texte de la station, entier');
        verifie(await texte('o-vol') === '30' && await js("$('tc-vol').max==='90' && $('tc-vol').value==='30' && !$('tc-vol').disabled"), 'volume 30, borné à 90 comme sur le poste');
        verifie(await js("$('tc-pre').children.length") === 8 && await js("$('tc-st').children.length") === 17 && await texte('tc-n') === '17', 'huit touches, dix-sept stations');
        verifie(await js(`${bouton('tc-pre', 'FRANCE INTER')}.getAttribute('aria-pressed')==='true' && $('tc-pre').children[1].disabled && $('tc-pre').children[1].textContent==='2libre'`),
            'la touche de la station écoutée est marquée, une touche libre ne se presse pas');
        verifie(await js(`${bouton('tc-st', 'FRANCE INTER')}.getAttribute('aria-pressed')==='true' && [...$('tc-st').children].filter(b=>b.getAttribute('aria-pressed')==='true').length===1`),
            'la station écoutée est marquée dans la liste, elle seule');
        verifie(await js(`${bouton('tc-st', 'GUILLEMETS')}.textContent`) === 'RADIO "GUILLEMETS" & <b>' && await js("!$('tc-st').querySelector('b')"), 'un nom avec guillemets et balises est du texte, pas du code');
        verifie(await texte('tc-marche') === 'Mettre en veille' && await js("$('tc-stop').hidden && $('tc-rappel').hidden && !$('tc-suiv').disabled"), 'boutons : veille, précédente, suivante');
        await vue('tel_marche');

        // 2. les ordres
        await js("$('tc-suiv').click()");
        verifie(await jusqua("$('tc-nom').textContent==='FRANCE MUSIQUE'") && (await tel()).ordres.join() === 'NEXT', 'suivante : FRANCE MUSIQUE, un seul ordre');
        await js(`${bouton('tc-pre', 'FIP')}.click()`);
        verifie(await jusqua("$('tc-nom').textContent==='FIP'") && await texte('tc-txt') === 'So What · Miles Davis', 'touche 3 : FIP, titre et artiste');
        await js(`${bouton('tc-pre', 'Radio Meuh')}.click()`);
        verifie(await jusqua("$('tc-nom').textContent==='Radio Meuh'") && await texte('tc-src') === 'Radio en ligne' &&
            await js("[...$('tc-st').children].every(b=>b.getAttribute('aria-pressed')==='false')") && await js(`${bouton('tc-pre', 'Radio Meuh')}.getAttribute('aria-pressed')==='true'`),
            'touche 4 : une radio en ligne ; plus aucune station DAB+ marquée');
        await js(`${bouton('tc-st', 'TSF JAZZ')}.click()`);
        verifie(await jusqua("$('tc-nom').textContent==='TSF JAZZ'") && (await tel()).ordres.join() === 'NEXT,P 3,P 4,SID F8F4', 'une station de la liste : ' + (await tel()).ordres.join(', '));

        // 3. le volume : un curseur que l'on tire n'envoie pas un ordre par cran, et la valeur lâchée est celle du poste
        await faux('tel=oubli');
        await js(`(async()=>{const c=$('tc-vol');for(let v=31;v<=60;v++){c.value=v;c.dispatchEvent(new Event('input',{bubbles:true}));await new Promise(r=>setTimeout(r,20))}
            c.dispatchEvent(new Event('change',{bubbles:true}))})()`);
        await dors(1200);
        let t = await tel();
        verifie(t.vol === 60 && t.ordres.length >= 2 && t.ordres.length <= 5 && t.ordres.at(-1) === 'VOL 60', 'curseur tiré de 31 à 60 en 0,6 s : ' + t.ordres.join(', '));
        verifie(await texte('o-vol') === '60', 'la valeur affichée ne revient pas en arrière pendant ce temps');
        await js("$('tc-plus').click()"); await dors(900); await js("$('tc-moins').click()"); await js("$('tc-moins').click()");
        verifie(await jusqua("$('o-vol').textContent==='58' && $('tc-vol').value==='58'") && (await tel()).vol === 58 && (await tel()).ordres.slice(-3).join() === 'VOL+,VOL-,VOL-',
            'boutons + et − : des crans que le poste fait lui-même (' + (await tel()).ordres.slice(-3).join(', ') + '), 62 puis 58');
        // le volume change sur le poste (sa molette) : la page le suit, et la même valeur qu'avant peut être redemandée
        await js("(()=>{const c=$('tc-vol');c.value=40;c.dispatchEvent(new Event('change',{bubbles:true}))})()"); await dors(2500);
        await faux('vol=30');
        verifie(await jusqua("$('o-vol').textContent==='30' && $('tc-vol').value==='30'"), 'volume changé à la molette du poste : la page le suit');
        await faux('tel=oubli');
        await js("(()=>{const c=$('tc-vol');c.value=40;c.dispatchEvent(new Event('change',{bubbles:true}))})()"); await dors(1200);
        t = await tel();
        verifie(t.vol === 40 && t.ordres.join() === 'VOL 40', 'la valeur dite avant ce changement se redemande : ' + (t.ordres.join(', ') || 'aucun ordre'));
        await js("(()=>{const c=$('tc-vol');c.value=100;c.dispatchEvent(new Event('change',{bubbles:true}))})()"); await dors(2500);
        verifie((await tel()).vol === 90 && await texte('o-vol') === '90', 'le curseur ne dépasse pas le volume maximal du poste');

        // 4. chercher une station
        verifie(await js("!$('tc-q').hidden"), 'plus de douze stations : le champ de recherche est là');
        await js("(()=>{const q=$('tc-q');q.value='culturé';q.dispatchEvent(new Event('input',{bubbles:true}))})()"); await dors(400);
        verifie(await js("$('tc-st').children.length") === 1 && await js("$('tc-st').children[0].textContent") === 'FRANCE CULTURE', 'recherche « culturé » : FRANCE CULTURE, accents et casse ignorés');
        await js("(()=>{const q=$('tc-q');q.value='zzz';q.dispatchEvent(new Event('input',{bubbles:true}))})()"); await dors(400);
        verifie(await texte('tc-st-note') === 'Aucune station ne porte ce nom.', 'recherche sans résultat : dit');
        await js("(()=>{const q=$('tc-q');q.value='';q.dispatchEvent(new Event('input',{bubbles:true}))})()"); await dors(400);

        // 5. veille et retour : la page reste, le poste se rallume d'ici
        await js("$('tc-marche').click()");
        verifie(await jusqua("$('p-tel').textContent==='En veille'") && await texte('tc-nom') === 'En veille' && await texte('tc-txt') === '' && await texte('tc-marche') === 'Allumer' &&
            await js("$('tc-prec').disabled && !$('tc-vol').disabled && !$('tc-st').children[0].disabled"), 'veille : dite, « Allumer » proposé, une station peut toujours être choisie');
        await vue('tel_veille');
        await js("$('tc-marche').click()");
        verifie(await jusqua("$('p-tel').textContent==='En marche'") && await texte('tc-nom') === 'TSF JAZZ', 'rallumé depuis la page : la dernière station');
        await js("$('tc-marche').click()"); await jusqua("$('p-tel').textContent==='En veille'");
        await js(`${bouton('tc-st', 'FRANCE INFO')}.click()`);
        verifie(await jusqua("$('tc-nom').textContent==='FRANCE INFO'") && await texte('p-tel') === 'En marche', 'une station choisie en veille allume le poste');

        // 6. un réveil sonne : arrêt et rappel seulement ; puis le minuteur
        await faux('reveil=2');
        verifie(await jusqua("$('p-tel').textContent==='Le réveil sonne'") && await js("$('tc-marche').hidden && !$('tc-stop').hidden && !$('tc-rappel').hidden && $('tc-st').children[0].disabled && $('tc-pre').children[0].disabled && $('tc-vol').disabled && $('tc-plus').disabled"),
            'réveil qui sonne : « Arrêter la sonnerie » et « Rappel » ; ni station ni volume (le réveil a le sien)');
        await vue('tel_reveil');
        await js("$('tc-rappel').click()");
        verifie(await jusqua("$('p-tel').textContent==='En veille'") && (await tel()).ordres.at(-1) === 'SNOOZE', 'rappel : le poste retourne en veille');
        await faux('reveil=3');
        verifie(await jusqua("$('p-tel').textContent==='Le minuteur sonne'") && await js("!$('tc-stop').hidden && $('tc-rappel').hidden && !$('tc-vol').disabled"), 'minuteur qui sonne : « Arrêter la sonnerie » seul ; la radio joue toujours, son volume se règle');
        await js("$('tc-stop').click()");
        verifie(await jusqua("$('p-tel').textContent==='En marche'") && (await tel()).ordres.at(-1) === 'STOP', 'minuteur arrêté : la radio continue');

        // 7. une touche rangée sur le poste : la liste se relit d'elle-même, une fois
        let listes = (await tel()).listes;
        await faux('touche=2:D:FRANCE CULTURE');
        verifie(await jusqua("$('tc-pre').children[1].textContent==='2FRANCE CULTURE' && !$('tc-pre').children[1].disabled"), 'touche 2 rangée sur le poste : elle paraît ici');
        await dors(4500);       // les lectures rapprochées qui suivent un ordre sont passées
        let avant = (await tel()).lectures; await dors(6000);
        const lus = (await tel()).lectures - avant, relues = (await tel()).listes - listes;
        verifie(lus >= 2 && lus <= 4, 'page ouverte, sans ordre : une lecture toutes les deux secondes (' + lus + ' en six secondes)');
        verifie(relues === 2, 'la liste n\'a été redemandée que pour ce changement (' + relues + ' lectures avec liste : une pendant que le poste la renvoie, une qui la reçoit)');
        // un téléphone joue sur le poste, en marche puis en veille : la page le montre dans les deux cas
        await faux('telephone=1');
        verifie(await jusqua("$('tc-nom').textContent==='Pixel 8' && $('tc-src').textContent==='Téléphone'") && await texte('tc-txt') === 'Blue in Green · Miles Davis', 'le téléphone joue : son nom, ce qu\'il joue');
        await js("$('tc-marche').click()");
        verifie(await jusqua("$('p-tel').textContent==='En veille, le téléphone joue'") && await texte('tc-nom') === 'Pixel 8' && await texte('tc-marche') === 'Allumer', 'poste en veille, le téléphone joue toujours : ' + await texte('p-tel'));
        await faux('telephone=0'); await js("$('tc-marche').click()");
        verifie(await jusqua("$('p-tel').textContent==='En marche' && $('tc-nom').textContent==='FRANCE INFO'"), 'téléphone arrêté, poste rallumé : la radio');
        await dors(4500);

        // 8. ce que la page ne fait pas : interroger quand on ne la regarde pas
        await js("location.hash='etat'"); await dors(600); avant = (await tel()).lectures; await dors(5000);
        verifie((await tel()).lectures === avant, 'autre section : la télécommande ne demande plus rien');
        await js("location.hash='telecommande'");
        verifie(await jusqua("$('p-tel').textContent==='En marche'"), 'de retour : état relu aussitôt');
        await js("Object.defineProperty(document,'hidden',{get:()=>true,configurable:true})"); await dors(600); avant = (await tel()).lectures; await dors(5000);
        verifie((await tel()).lectures === avant, 'onglet caché : plus aucune lecture');
        await js("delete document.hidden"); await dors(2500);
        verifie((await tel()).lectures > avant, 'onglet revenu : les lectures reprennent');
        // poste en veille, page oubliée ouverte dix minutes : elle le laisse dormir, et un geste la réveille
        await js("$('tc-marche').click()"); await jusqua("$('p-tel').textContent==='En veille'");
        await js("T.vu=Date.now()-PAUSE-1000"); await dors(4500);
        verifie(/En pause/.test(await texte('p-tel')) && /laisse dormir/.test(await texte('tc-msg')) && await js("$('tc-marche').disabled"), 'en veille, dix minutes sans geste : ' + await texte('p-tel'));
        avant = (await tel()).lectures; await dors(5000);
        verifie((await tel()).lectures === avant, 'en pause : plus aucune lecture, le module peut dormir');
        await vue('tel_pause');
        await js("document.body.dispatchEvent(new PointerEvent('pointerdown',{bubbles:true}))");
        verifie(await jusqua("$('p-tel').textContent==='En veille' && !$('tc-marche').disabled && $('tc-msg').textContent===''"), 'un geste : la télécommande reprend');
        await js("$('tc-marche').click()"); await jusqua("$('p-tel').textContent==='En marche'");

        // 9. pannes : dites, et rien à presser
        await faux('muet=1');
        verifie(await jusqua("/pas relié à son module/.test($('p-tel').textContent)") && await js("$('tc-marche').disabled && $('tc-vol').disabled && $('tc-st').children[0].disabled"), 'module sans liaison avec la radio : ' + await texte('p-tel'));
        await faux('muet=0');
        verifie(await jusqua("$('p-tel').textContent==='En marche' && !$('tc-marche').disabled"), 'liaison revenue : tout reprend');
        // le module n'a pas d'état à rendre : un instant (il vient de redémarrer), la page attend ; au-delà de cinq secondes, elle dit pourquoi
        await faux('ancien=1');
        verifie(await jusqua("$('p-tel').textContent==='Lecture…' && $('tc-marche').disabled"), 'module sans état : la page attend d\'abord, sans crier à la panne');
        await dors(2000);
        verifie(await texte('p-tel') === 'Lecture…', 'toujours en attente deux secondes après');
        await dors(4500);
        verifie(/version 0\.18\.0/.test(await texte('p-tel')) && await js("$('tc-marche').disabled"), 'radio d\'avant la 0.18.0 : ' + await texte('p-tel'));
        await faux('ancien=0'); await jusqua("$('p-tel').textContent==='En marche'");
        await faux('ancien=1'); await jusqua("$('p-tel').textContent==='Lecture…'"); await faux('ancien=0');
        verifie(await jusqua("$('p-tel').textContent==='En marche'") , 'module redémarré page ouverte : « Lecture… » un instant, puis l\'état');
        // la radio se tait (plantée, ou débranchée du module qui, lui, répond) : dit au bout de deux états manqués, pas avant
        await faux('age=18000'); await dors(5000);
        verifie(await texte('p-tel') === 'En marche' && !await js("$('tc-marche').disabled"), 'un état de la radio perdu en route : rien ne change à l\'écran');
        await faux('age=30000');
        verifie(await jusqua("$('p-tel').textContent==='Le poste ne répond plus' && $('tc-marche').disabled && $('tc-st').children[0].disabled"), 'radio muette depuis trente secondes : ' + await texte('p-tel'));
        await faux('age=-1');
        verifie(await jusqua("$('p-tel').textContent==='En marche' && !$('tc-marche').disabled"), 'elle reparle : tout reprend');
        // la page revient après un silence : l'état gardé par le module est ancien, elle attend le nouveau sans crier à la panne
        await js("location.hash='etat'"); await dors(6000); await faux('age=40000'); await js("location.hash='telecommande'"); await dors(1500);
        verifie(await texte('p-tel') === 'En marche', 'retour après un silence : pas de fausse alerte pendant que le poste redit son état');
        await faux('age=-1'); await dors(1000);
        // (le compte des requêtes simultanées se lit avant : figé puis relancé, le faux poste sert d'un coup celles que la page a abandonnées)
        const f = await faux();
        poste.kill('SIGSTOP');
        const dit = await (async () => { for (let i = 0; i < 125; i++) { if (await js("/Pas de réponse du module/.test($('p-tel').textContent) && $('tc-marche').disabled")) return true; await dors(200); } return false; })();
        verifie(dit, 'module qui ne répond plus : ' + await texte('p-tel'));
        poste.kill('SIGCONT');
        verifie(await (async () => { for (let i = 0; i < 100; i++) { if (await js("$('p-tel').textContent==='En marche'")) return true; await dors(200); } return false; })(), 'module revenu : la page reprend seule');

        // 10. écran large
        await cdp('Emulation.setDeviceMetricsOverride', { width: 1280, height: 900, deviceScaleFactor: 1, mobile: false }); await dors(800);
        await vue('tel_large');
        verifie(f.attentes === 0, 'jamais deux requêtes à la fois vers le module (' + f.requetes + ' requêtes)');
        verifie(!erreurs.length, 'aucune erreur de script' + (erreurs.length ? ' : ' + erreurs.join(' | ') : ''));
        ws.close();
    } finally { poste.kill('SIGCONT'); chrome.kill(); poste.kill(); await dors(500); fs.rmSync(dir, { recursive: true, force: true, maxRetries: 5 }); }
    console.log('télécommande : ' + ko + ' échec(s)'); process.exit(ko ? 1 : 0);
})().catch(e => { console.log('ÉCHEC  ' + (e.stack || e)); process.exit(1); });
