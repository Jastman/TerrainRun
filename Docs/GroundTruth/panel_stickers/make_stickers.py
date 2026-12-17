# Printable label sheet for the Xtension cabinet (US Letter, 300 dpi). Print at 100%, no scaling.
from PIL import Image, ImageDraw, ImageFont
DPI = 300
mm = lambda v: int(round(v * DPI / 25.4))
W, H = mm(215.9), mm(279.4)
F = "C:/Windows/Fonts/arialbd.ttf"; R = "C:/Windows/Fonts/arial.ttf"
font = lambda s, b=True: ImageFont.truetype(F if b else R, s)
img = Image.new("RGB", (W, H), "white"); d = ImageDraw.Draw(img)
AMBER, DARK, GREY, CUT = (245, 166, 35), (20, 24, 28), (90, 94, 98), (170, 170, 170)
def ctext(xy, t, f, fill): d.text(xy, t, font=f, fill=fill, anchor="mm")
ctext((W // 2, mm(12)), "TERRAIN RUN ARCADE  -  panel labels", font(mm(6)), DARK)
ctext((W // 2, mm(20)), "Print at 100% (no 'fit to page'). Cut on the thin grey lines. Letters match the on-screen prompts.", font(mm(3.6), False), GREY)

# --- button discs: 3 rows of A-H (P1, P2, spares). 24 mm discs.
used = set("ABCDEF"); dia = mm(21); gap = mm(3)
x0 = (W - (8 * dia + 7 * gap)) // 2
rows = [("PLAYER ONE", "ABCDEFGH"), ("PLAYER TWO", "ABCDEFGH"), ("SPARES", "ABCDEFAC")]
y = mm(30)
for name, letters in rows:
    d.text((x0, y), name, font=font(mm(3.4)), fill=GREY, anchor="ls")
    cy = y + mm(3) + dia // 2
    for i, L in enumerate(letters):
        cx = x0 + i * (dia + gap) + dia // 2
        on = L in used
        d.ellipse([cx - dia // 2, cy - dia // 2, cx + dia // 2, cy + dia // 2], fill=AMBER if on else GREY, outline=CUT, width=2)
        ctext((cx, cy - mm(0.4)), L, font(mm(13)), DARK if on else "white")
    y = cy + dia // 2 + mm(8)

# --- legend plates (one per player): what the lettered buttons do
def plate(x, y, w, h, title, lines):
    d.rounded_rectangle([x, y, x + w, y + h], radius=mm(2), fill=DARK, outline=CUT, width=2)
    d.text((x + mm(4), y + mm(5.5)), title, font=font(mm(3.6)), fill=(200, 200, 200), anchor="lm")
    for i, (k, t) in enumerate(lines):
        yy = y + mm(12) + i * mm(7.2)
        d.ellipse([x + mm(4), yy - mm(2.8), x + mm(9.6), yy + mm(2.8)], fill=AMBER)
        ctext((x + mm(6.8), yy), k, font(mm(4.2)), DARK)
        d.text((x + mm(12.5), yy), t, font=font(mm(4.6)), fill="white", anchor="lm")
    return h
lines = [("A", "BOOST  /  UP"), ("B", "BRAKE  /  DOWN"), ("C", "COPTER BOOST / FLIP PITCH"), ("D", "CAMERA VIEW"), ("E", "LEFT  (rudder / turn)"), ("F", "RIGHT  (rudder / turn)")]
pw, ph = mm(84), mm(54)
plate((W // 2 - pw - mm(6)), y, pw, ph, "PLAYER ONE", lines)
plate((W // 2 + mm(6)), y, pw, ph, "PLAYER TWO", lines)
y += ph + mm(10)

# --- control name plates
def pill(x, y, w, h, big, small):
    d.rounded_rectangle([x, y, x + w, y + h], radius=mm(2), fill=DARK, outline=CUT, width=2)
    ctext((x + w // 2, y + h * 0.36), big, font(mm(6)), AMBER)
    ctext((x + w // 2, y + h * 0.72), small, font(mm(3.6), False), "white")
pw2, ph2 = mm(52), mm(18)
sx = (W - (3 * pw2 + 2 * mm(8))) // 2
pill(sx, y, pw2, ph2, "STICK", "Planes: pull back to climb")
pill(sx + pw2 + mm(8), y, pw2, ph2, "BALL", "spin the globe, menus")
pill(sx + 2 * (pw2 + mm(8)), y, pw2, ph2, "STICK", "Planes: pull back to climb")
y += ph2 + mm(6)
pill(sx, y, pw2, ph2, "COIN", "insert credit")
pill(sx + pw2 + mm(8), y, pw2, ph2, "START", "begin / confirm")
pill(sx + 2 * (pw2 + mm(8)), y, pw2, ph2, "SELECT", "(optional)")
ctext((W // 2, H - mm(18)), "Planes default: pull back (Down) to climb, push forward (Up) to dive. C on the briefing reverses pitch.", font(mm(3.6), False), GREY)
ctext((W // 2, H - mm(12)), "Copters: A = UP, B = DOWN, hold C while moving to boost.   Planes: A = BOOST, B = BRAKE.   G, H are spare.", font(mm(3.6), False), GREY)
img.save("Docs/GroundTruth/panel_stickers/arcade_panel_labels.png", dpi=(DPI, DPI))
img.save("Docs/GroundTruth/panel_stickers/arcade_panel_labels.pdf", resolution=DPI)
