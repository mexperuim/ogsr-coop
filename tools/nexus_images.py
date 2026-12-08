# Nexus gallery cards (1920x1080 JPG) from the repo's showcase screenshots and GIFs -> nexus/images/
import os, glob
from PIL import Image, ImageDraw, ImageFilter, ImageEnhance, ImageFont
R = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
SH = os.path.join(R, 'showcase', 'screenshots'); CL = os.path.join(R, 'showcase', 'clips')
OUT = os.path.join(R, 'nexus', 'images'); os.makedirs(OUT, exist_ok=True)
W, H = 1920, 1080
BG = (20, 22, 16); INK = (236, 230, 206); SOFT = (186, 180, 156); HOT = (242, 194, 48)

def font(sz, bold=True):
    f = ImageFont.truetype('C:/Windows/Fonts/bahnschrift.ttf', sz)
    try: f.set_variation_by_name('Bold' if bold else 'Regular')
    except Exception: pass
    return f

def shot(name): return Image.open(glob.glob(os.path.join(SH, '*' + name + '*'))[0]).convert('RGB')
def gif_frame(name, k=None):
    im = Image.open(os.path.join(CL, name)); im.seek(im.n_frames // 2 if k is None else k); return im.convert('RGB')

def backdrop(im):
    s = max(W / im.width, H / im.height); b = im.resize((int(im.width * s) + 1, int(im.height * s) + 1), Image.LANCZOS)
    b = b.crop(((b.width - W) // 2, (b.height - H) // 2, (b.width - W) // 2 + W, (b.height - H) // 2 + H))
    return ImageEnhance.Brightness(b.filter(ImageFilter.GaussianBlur(14))).enhance(0.35)

def fit(im, bw, bh):
    s = min(bw / im.width, bh / im.height); return im.resize((int(im.width * s), int(im.height * s)), Image.LANCZOS)

def frame(c, im, x, y, label=None):
    d = ImageDraw.Draw(c); d.rectangle((x - 4, y - 4, x + im.width + 3, y + im.height + 3), fill=(70, 66, 48)); c.paste(im, (x, y))
    if label:
        tw = d.textlength(label, font=font(30)); d.rectangle((x, y, x + tw + 28, y + 48), fill=(0, 0, 0))
        d.text((x + 14, y + 24), label, font=font(30), fill=HOT, anchor='lm')

def header(c, title, sub, tag='CO-OP'):
    d = ImageDraw.Draw(c)
    d.rounded_rectangle((70, 58, 70 + d.textlength(tag, font=font(34)) + 36, 112), 8, fill=HOT)
    d.text((88, 85), tag, font=font(34), fill=(26, 22, 6), anchor='lm')
    d.text((70, 170), title, font=font(78), fill=INK, anchor='lm')
    d.text((72, 238), sub, font=font(36, False), fill=SOFT, anchor='lm')

def footer(c):
    ImageDraw.Draw(c).text((W - 60, H - 40), 'OGSR Gunslinger Addon  |  Co-op', font=font(26, False), fill=SOFT, anchor='rm')

def save(c, n): footer(c); c.save(os.path.join(OUT, n), quality=90); print(n)

# 01 main image: one screen, the host with a partner walking ahead (no split views anywhere)
c = shot('host_and_partner_cordon').resize((W, H))
grad = Image.new('L', (W, H)); gd = ImageDraw.Draw(grad)
for x in range(W): gd.line((x, 0, x, H), fill=max(0, int(230 - x * 0.32)))
c = Image.composite(Image.new('RGB', (W, H), (12, 13, 9)), c, grad)
d = ImageDraw.Draw(c)
d.text((90, 330), 'OGSR GUNSLINGER ADDON', font=font(64), fill=INK, anchor='lm')
d.text((84, 455), 'CO-OP', font=font(190), fill=HOT, anchor='lm')
d.text((92, 585), "Don't walk the Zone alone.", font=font(50), fill=INK, anchor='lm')
d.text((92, 650), 'The whole campaign with a friend.', font=font(38, False), fill=SOFT, anchor='lm')
d.text((92, 700), 'Your own character, gear and health.', font=font(38, False), fill=SOFT, anchor='lm')
save(c, '01_main.jpg')

# 02 ride together (one screen)
c = backdrop(shot('guest_in_car_seen_by_host')); header(c, 'Ride together', 'Driver and passenger, and the passenger can lean out and shoot')
im = fit(shot('guest_in_car_seen_by_host'), 1500, 720); frame(c, im, (W - im.width) // 2, 300, 'Your partner in the passenger seat')
save(c, '02_ride_together.jpg')

# 05 see each other
c = backdrop(shot('host_sees_guest_armed')); header(c, 'See your partner in full', 'Outfit, weapon and addons, aiming, firing, reloads, grenades, flashlight')
a = fit(shot('host_sees_guest_armed'), 860, 600); b = fit(shot('guest_sees_host_talking'), 860, 600)
frame(c, a, 90, 330, 'Guest, seen by the host'); frame(c, b, W - 90 - b.width, 330, 'Host at Sidorovich, seen by the guest')
save(c, '03_see_each_other.jpg')

# 06 item animations
c = Image.new('RGB', (W, H), BG); header(c, 'Item animations made for co-op', 'Your partner sees you eat, drink, heal, smoke, read the PDA and play music')
G = ['guest_medkit_seen_by_host.gif', 'guest_antirad_seen_by_host.gif', 'guest_bandage_seen_by_host.gif', 'guest_pills_seen_by_host.gif',
     'guest_energy_drink_seen_by_host.gif', 'guest_canned_food_seen_by_host.gif', 'guest_smoking_seen_by_host.gif', 'guest_repair_kit_seen_by_host.gif',
     'guest_pda_seen_by_host.gif', 'guest_guitar_seen_by_host.gif']
L = ['Medkit', 'Antirad', 'Bandage', 'Pills', 'Drinks', 'Canned food', 'Smoking', 'Repair kit', 'PDA', 'Guitar']
for i, (g, lab) in enumerate(zip(G, L)):
    im = ImageEnhance.Brightness(fit(gif_frame(g), 330, 300)).enhance(1.35); x = 95 + (i % 5) * 352 + (330 - im.width) // 2; y = 300 + (i // 5) * 370
    frame(c, im, x, y); ImageDraw.Draw(c).text((95 + (i % 5) * 352 + 165, y + 325), lab, font=font(32), fill=INK, anchor='mm')
save(c, '04_item_animations.jpg')

# 07 antirad + first-person smoking
c = Image.new('RGB', (W, H), BG); header(c, 'Antirad and smoking', 'An injector shot into the forearm, and a cigarette on your own screen')
a = fit(gif_frame('antirad_animation_closeup.gif', 15), 520, 680); frame(c, a, 90, 320, 'Antirad')
b = fit(gif_frame('guest_antirad_seen_by_host.gif', 20), 520, 680); frame(c, b, 90 + a.width + 40, 320, 'In game')
s = fit(gif_frame('guest_first_person_smoking.gif', 14), W - (90 + a.width + 40 + b.width + 40) - 90, 680)
frame(c, s, W - 90 - s.width, 320, 'Smoking, first person')
save(c, '05_antirad_and_smoking.jpg')

# 08 whole campaign
c = backdrop(shot('guest_radiation_zone')); header(c, 'The whole campaign', 'All 23 story levels checked, travelling together')
im = fit(shot('guest_radiation_zone'), 900, 600); frame(c, im, 90, 320)
d = ImageDraw.Draw(c); y = 340
for t in ('Shared quests and rewards', 'Same NPCs, fights, loot and weather', 'Anomalies, blowouts and psy fields hit both',
          'Own inventory, health, radiation, food, sleep', 'Trade with each other', 'Encrypted, optional password',
          'Tailscale, ZeroTier, Radmin VPN or a port', 'Single-player stays untouched'):
    d.text((1060, y), '+', font=font(40), fill=HOT, anchor='lm'); d.text((1105, y), t, font=font(36, False), fill=INK, anchor='lm'); y += 82
save(c, '06_whole_campaign.jpg')
