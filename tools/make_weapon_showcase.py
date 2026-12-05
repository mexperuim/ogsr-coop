import os, re, sys, glob, json
from PIL import Image, ImageDraw, ImageFont
cfg = sys.argv[1]; tex = sys.argv[2]; out = sys.argv[3]
secs = {}; order = []
for f in glob.glob(os.path.join(cfg, '**', '*.ltx'), recursive=True):
    cur = None
    for line in open(f, encoding='cp1251', errors='replace'):
        line = line.split(';')[0].split('//')[0].strip()
        if not line or line.startswith('#'): continue
        m = re.match(r'^\[([^\]]+)\]\s*(?::\s*(.*))?$', line)
        if m:
            cur = m.group(1).strip().lower()
            secs[cur] = {'__p': [p.strip().lower() for p in (m.group(2) or '').split(',') if p.strip()], '__f': f}
            order.append(cur); continue
        if cur and '=' in line:
            k, v = line.split('=', 1); secs[cur][k.strip().lower()] = v.strip()
def get(s, k, seen=None):
    seen = seen or set()
    if s not in secs or s in seen: return None
    seen.add(s)
    if k in secs[s]: return secs[s][k]
    for p in secs[s]['__p']:
        v = get(p, k, seen)
        if v is not None: return v
    return None
# strings
st = {}
for f in glob.glob(os.path.join(cfg, 'text', 'eng', '*.xml')):
    raw = open(f, 'rb').read()
    enc = 'utf-8' if b'encoding="utf-8"' in raw[:100].lower() else 'cp1251'
    t = raw.decode(enc, errors='replace')
    for m in re.finditer(r'<string id="([^"]+)">\s*<text>(.*?)</text>', t, re.S): st[m.group(1)] = m.group(2).strip()
weap = {}
for s in order:
    c = (get(s, 'class') or '').upper()
    if not (c.startswith('WP_') or c in ('G_F1','G_RGD5','G_RPG7','G_FAKE')): continue
    if s.endswith('_hud') or get(s, 'inv_grid_x') is None: continue
    if c == 'G_FAKE' or 'fake' in s: continue
    name = get(s, 'inv_name') or s
    name = st.get(name, name).replace('gunsl_wpn_rgm-40', 'RGM-40 Kastet')
    if 'FAKE' in name: continue
    try: gx, gy, gw, gh = (int(float(get(s, k))) for k in ('inv_grid_x','inv_grid_y','inv_grid_width','inv_grid_height'))
    except Exception: continue
    key = (name, gx, gy)
    if key in weap: continue
    weap[key] = dict(grp=int(get(s,'icon_group') or 0), slot=(get(s,'slot') or '').strip(), section=s, name=name, cls=c, icon=(gx, gy, gw, gh), cost=get(s, 'cost'), ammo=(get(s,'ammo_class') or '').split(',')[0])
ims = {0: Image.open(tex).convert('RGBA'), 2: Image.open(tex.replace('.dds','_2.dds')).convert('RGBA')}; S = 50
W = sorted(weap.values(), key=lambda w: (w['cls'], w['name'].lower()))
os.makedirs(os.path.join(out, 'icons'), exist_ok=True)
for w in W:
    gx, gy, gw, gh = w['icon']
    im = ims[w['grp']]
    w['img'] = im.crop((gx*S, gy*S, (gx+gw)*S, (gy+gh)*S))
    w['file'] = 'icons/' + re.sub(r'[^\w\- .]', '', w['name']).strip() + ' (' + w['section'] + ').png'; w['img'].resize((w['img'].width*3, w['img'].height*3), Image.LANCZOS).save(os.path.join(out, w['file']))
# contact sheet grouped
def ammo(w): return w['ammo'].lower()
groups = [('Pistols', lambda w: w['slot'] == '1' and w['cls'].startswith('WP_')),
          ('Shotguns', lambda w: w['cls'] in ('WP_SHOTG','WP_BM16','WP_ASHTG') or '12x' in ammo(w)),
          ('Sniper rifles', lambda w: w['cls'] in ('WP_SVD','WP_SVU','WP_VINT') or 'gauss' in w['section']),
          ('Launchers & machine gun', lambda w: w['cls'] in ('WP_RPG7','WP_RG6') or 'rgm' in w['section'] or w['section'].startswith('wpn_pk')),
          ('Assault rifles & SMGs', lambda w: w['cls'] in ('WP_AK74','WP_LR300','WP_GROZA','WP_VAL')),
          ('Melee & grenades', lambda w: w['cls'] in ('WP_KNIFE','G_F1','G_RGD5') or 'knife' in w['section'] or w['section'] in ('wpn_crowbar','wpn_pipe') ),
          ('Scopes, binoculars & other', lambda w: True)]
used = set(); G = []
for gname, fn in groups:
    items = [w for w in W if w['section'] not in used and fn(w)]
    for w in items: used.add(w['section'])
    if items: G.append((gname, items))
font = ImageFont.truetype('arial.ttf', 13); hfont = ImageFont.truetype('arialbd.ttf', 22)
CW, CH, COLS = 260, 150, 6
rows = sum((len(i)+COLS-1)//COLS for _, i in G)
sheet = Image.new('RGB', (CW*COLS+20, rows*CH + len(G)*40 + 70), (28, 30, 32)); d = ImageDraw.Draw(sheet)
d.text((10, 15), f'OGSR Gunslinger Addon - all weapons ({len(W)})', font=hfont, fill=(235, 220, 160))
y = 60
md = ['# OGSR Gunslinger Addon - weapons', '', f'{len(W)} weapons (from the game configs; icons from ui_icon_equipment). Sheet: weapons_sheet.png', '']
for gname, items in G:
    d.text((10, y), gname, font=hfont, fill=(200, 200, 200)); y += 36
    md += [f'## {gname}', '', '| Icon | Name | Section | Ammo |', '|---|---|---|---|']
    for i, w in enumerate(items):
        x = 10 + (i % COLS) * CW; yy = y + (i // COLS) * CH
        img = w['img']; sc = min((CW-20)/img.width, (CH-34)/img.height, 1.6)
        img = img.resize((max(1,int(img.width*sc)), max(1,int(img.height*sc))), Image.LANCZOS)
        sheet.paste(img, (x + (CW-img.width)//2, yy + (CH-30-img.height)//2), img)
        nm = w['name'] if len(w['name']) < 34 else w['name'][:32]+'..'
        d.text((x + 6, yy + CH - 28), nm, font=font, fill=(230, 230, 230))
        md.append(f"| ![]({w['file'].replace(' ', '%20')}) | {w['name']} | `{w['section']}` | {w['ammo']} |")
    y += ((len(items)+COLS-1)//COLS) * CH + 4; md.append('')
sheet.save(os.path.join(out, 'weapons_sheet.png'))
open(os.path.join(out, 'WEAPONS.md'), 'w', encoding='utf-8').write('\n'.join(md))
print(len(W)); print(sorted(set(w['cls'] for w in W)))
