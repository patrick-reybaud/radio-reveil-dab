# Ce que le module doit trouver dans une réponse de l'annuaire, compté par un autre programme.
# usage : python3 -I compte.py réponse.json  ->  « trouvées écartées davantage »
import json, sys
MAX, URL_MAX, OBJ_MAX = 60, 200, 4096
raw = open(sys.argv[1], 'rb').read()
# descriptions de stations telles qu'elles sont dans le fichier, pour connaître leur taille
dec = json.JSONDecoder(); txt = raw.decode('utf-8'); i = txt.index('[') + 1; objs = []
while True:
    while i < len(txt) and txt[i] in ' \n\r\t,': i += 1
    if i >= len(txt) or txt[i] == ']': break
    o, j = dec.raw_decode(txt, i); objs.append((o, len(txt[i:j].encode('utf-8')))); i = j
def gone(c):
    c = ord(c)
    return c >= 0x1F000 or 0x2190 <= c <= 0x2BFF or 0xFE00 <= c <= 0xFE0F or c in (0x200B, 0x200C, 0x200D, 0xFEFF) or 0xE000 <= c <= 0xF8FF or 0x80 <= c < 0xA0
def blank(c):
    c = ord(c)
    return c <= 32 or c == 127 or c == 0xA0 or 0x2000 <= c <= 0x200A or c in (0x202F, 0x3000)
found, bad, more, seen = 0, 0, 0, set()
for s, size in objs:
    if size >= OBJ_MAX: bad += 1; continue
    name = s.get('name'); name = name if isinstance(name, str) else ''
    name = ''.join(c for c in name if not gone(c) and not blank(c))
    url = s.get('url_resolved') or s.get('url') or ''
    if not isinstance(url, str): url = ''
    if not name or not url: continue
    codec = str(s.get('codec', '')).upper()
    okurl = len(url.encode()) < URL_MAX and url.startswith(('http://', 'https://')) and all(32 < ord(c) < 127 for c in url)
    hls = s.get('hls'); hls = int(hls) if isinstance(hls, (int, float)) else 0
    if codec not in ('MP3', 'AAC', 'AAC+') or hls or not okurl: bad += 1; continue
    if url in seen: continue
    if found >= MAX: more = 1; break
    seen.add(url); found += 1
print(found, bad, more)
