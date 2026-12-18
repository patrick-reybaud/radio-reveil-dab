"""Run with FreeCAD's bundled Python; inspection and reproducible export entry point."""
import argparse
import os
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
sys.path.append('/Applications/FreeCAD.app/Contents/Resources/lib')
import FreeCAD as App
import Part

parser = argparse.ArgumentParser()
parser.add_argument('action', choices=['inspect', 'interfaces', 'build', 'render', 'audit'])
parser.add_argument('--out', default=str(ROOT))
args = parser.parse_args()

if args.action == 'inspect':
    import Import
    doc = App.newDocument('Source')
    Import.insert(str(ROOT / 'STM32H747I-DISCO.step'), doc.Name)
    doc.recompute()
    for o in doc.Objects:
        if hasattr(o, 'Shape'):
            print(o.Name, o.Label, o.Shape.BoundBox, 'solids', len(o.Shape.Solids), 'faces', len(o.Shape.Faces), flush=True)
    doc = App.openDocument(str(ROOT / 'radio_reveil_tuner.FCStd'))
    print('Saved board placements:')
    for o in doc.Objects:
        if o.Label.startswith(('MB1248', 'MB1166')):
            print(o.Label, o.getGlobalPlacement(), o.Shape.BoundBox, flush=True)
elif args.action == 'interfaces':
    import json
    doc = App.openDocument(str(Path(args.out) / 'radio_reveil_tuner.FCStd'))
    for o in doc.Objects:
        if o.Label.startswith('MB1166'):
            shape=o.Shape.copy()
            shape.Placement=o.getGlobalPlacement()
            front=shape.BoundBox.YMin
            for f in shape.Faces:
                if abs(f.BoundBox.YMin-front)<.001 and f.BoundBox.YLength<.001:
                    print('Face avant écran',f.BoundBox,flush=True)
                    for e in f.OuterWire.Edges:
                        print(json.dumps({'curve':type(e.Curve).__name__,'radius':getattr(e.Curve,'Radius',None),
                              'vertices':[(v.Point.x,v.Point.y,v.Point.z) for v in e.Vertexes]}),flush=True)
elif args.action == 'build':
    os.environ['RADIO_OUT'] = str(Path(args.out).resolve())
    Path(args.out).mkdir(parents=True, exist_ok=True)
    import radio_reveil_tuner
    radio_reveil_tuner.main()
elif args.action == 'audit':
    import json
    import radio_reveil_tuner as tuner
    doc = App.openDocument(str(Path(args.out) / 'radio_reveil_tuner.FCStd'))
    from validate import validate
    result = validate(doc, tuner)
    (Path(args.out) / 'validation.json').write_text(json.dumps(result, indent=2, ensure_ascii=False))
    print(json.dumps(result, indent=2, ensure_ascii=False), flush=True)
    if result['errors']:
        raise SystemExit(1)
else:
    import FreeCADGui as Gui
    Gui.showMainWindow()
    # Qt applique la locale du terminal. Avec une virgule décimale (LANG=fr_FR), FreeCAD relit les
    # décimaux négatifs de Params comme du texte : la feuille est en erreur et le rendu ne finit pas.
    import locale
    locale.setlocale(locale.LC_NUMERIC, 'C')
    doc = App.openDocument(str(Path(args.out) / 'radio_reveil_tuner.FCStd'))
    for o in doc.Objects:
        if o.TypeId in ('App::Part', 'App::DocumentObjectGroup', 'PartDesign::Body') or o.TypeId.startswith('Part::'):
            o.Visibility = True
        if o.TypeId == 'PartDesign::Body':
            for child in o.Group:
                if child.ViewObject:
                    child.Visibility = child == o.Tip
    # Panneaux JLCPCB (version basse) : les circuits importés remplacent à l'écran les panneaux simples.
    pcb = [n for n in ('Facade_JLCPCB', 'Dos_JLCPCB') if doc.getObject(n)]
    shown = {'Facade': 'Facade_JLCPCB' if pcb else 'Facade', 'Dos': 'Dos_JLCPCB' if pcb else 'Dos'}
    for n in pcb:
        doc.getObject(n[:-len('_JLCPCB')]).Visibility = False
    doc.recompute()
    from radio_lib import style_document
    style_document(doc)
    Gui.activeDocument().activeView().setAnimationEnabled(False) if hasattr(Gui.activeDocument().activeView(), 'setAnimationEnabled') else None
    view = Gui.activeDocument().activeView()
    view.setCameraType('Orthographic')
    Gui.getMainWindow().resize(1600, 1000)
    Gui.updateGui()
    def shot(name, rotation):
        view.setCameraOrientation(rotation.Q)
        view.fitAll()
        Gui.updateGui()
        view.saveImage(str(Path(args.out) / name), 1600, 1000, 'White')
    # Camera local +Z points towards observer; +Y is screen up.
    def camera(direction):
        return App.Rotation(App.Vector(1, 0, 0), App.Vector(0, 0, 1), App.Vector(*direction), 'ZYX')
    shot('tuner_face.png', camera((0, -1, 0)))
    shot('tuner_iso_face.png', camera((1, -2, 1)))
    shot('tuner_dos.png', camera((0, 1, 0)))
    for name in ('Dessus', 'Cote_D'):
        doc.getObject(name).Visibility = False
    shot('tuner_ecorche.png', camera((1, 2, 1.2)))
    # Version basse (14/12/2026) : câblage vu de derrière, dos masqué ; saignées de la planche du bas vues de gauche.
    if doc.getObject('Cablage'):
        doc.getObject(shown['Dos']).Visibility = False
        shot('tuner_cablage.png', camera((0.7, 1.6, 1.4)))
        doc.getObject(shown['Dos']).Visibility = True
        for name in ('Dessus', 'Cote_D'):
            doc.getObject(name).Visibility = True
        doc.getObject('Cote_G').Visibility = False
        shot('tuner_saignee.png', camera((-1, -0.3, 0.35)))
        doc.getObject('Cote_G').Visibility = True
    for o in doc.RootObjects:
        if hasattr(o, 'Visibility'):
            o.Visibility = False
    doc.getObject('Composants').Visibility = True
    for name in ('Repere_facade', 'Embase_C8', 'SMA_antenne', 'Cable_SMB', 'Antenne_telescopique', 'Visserie'):
        doc.getObject(name).Visibility = False
    doc.getObject(shown['Dos']).Visibility = True
    doc.getObject('Repere_dos').Visibility = True
    shot('tuner_dos_interieur.png', camera((0, -1, 0)))
    # Version basse : la planche du bas seule, vue de dessus, avec ses saignées à couper.
    if doc.getObject('Cablage'):
        for o in doc.RootObjects:
            if hasattr(o, 'Visibility'):
                o.Visibility = False
        doc.getObject('Dessous').Visibility = True
        shot('tuner_planche_bas.png', camera((0.5, -1, 1.5)))
    # Restore the assembled document.
    for name in ('Dessus', 'Dessous', 'Cote_D', 'Cote_G', shown['Facade'], shown['Dos'], 'Composants', 'Repere_facade', 'Repere_dos', 'Embase_C8', 'SMA_antenne', 'Cable_SMB', 'Antenne_telescopique', 'Visserie'):
        doc.getObject(name).Visibility = True
    shot('tuner_iso_face.png', camera((1, -2, 1)))
    doc.save()
    print('Rendus et document sauvegardés.', flush=True)
    # FreeCADGui embedded in Python on macOS crashes during interpreter teardown.
    # All exports and checks above must finish before this normal batch exit.
    os._exit(0)
