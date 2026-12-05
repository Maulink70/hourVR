# Draws the hourVR icon: a VR headset whose visor shows a clock. Writes the PNG and the ICO.
import math, sys
from PIL import Image, ImageDraw, ImageChops

S = 2048  # working size, reduced afterwards
NAVY, WHITE, AMBER = (15, 23, 42, 255), (255, 255, 255, 255), (255, 176, 0, 255)

def p(v):
    return int(round(v * S / 100.0))

def mask():
    return Image.new("L", (S, S), 0)

def draw_icon(simple=False):
    img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    d.rounded_rectangle([p(3), p(3), p(97), p(97)], radius=p(22), fill=NAVY)

    stroke = 8.0 if simple else 6.6
    # Head strap: an arc above the visor.
    if not simple:
        strap = mask()
        ds = ImageDraw.Draw(strap)
        ds.ellipse([p(21), p(15), p(79), p(71)], fill=255)
        ds.ellipse([p(21 + 5.2), p(15 + 5.2), p(79 - 5.2), p(71 - 5.2)], fill=0)
        ds.rectangle([0, p(43), S, S], fill=0)
        img.paste(Image.new("RGBA", (S, S), WHITE), (0, 0), strap)

    # Visor: a wide rounded shape with a notch for the nose.
    x0, x1, y0, y1 = (10, 90, 34, 78) if simple else (11, 89, 37, 77)
    notch_y, notch_r = y1 + 2.5, 8.5
    outer = mask()
    do = ImageDraw.Draw(outer)
    do.rounded_rectangle([p(x0), p(y0), p(x1), p(y1)], radius=p(15), fill=255)
    do.ellipse([p(50 - notch_r), p(notch_y - notch_r), p(50 + notch_r), p(notch_y + notch_r)], fill=0)
    inner = mask()
    di = ImageDraw.Draw(inner)
    di.rounded_rectangle([p(x0 + stroke), p(y0 + stroke), p(x1 - stroke), p(y1 - stroke)], radius=p(15 - stroke), fill=255)
    r2 = notch_r + stroke
    di.ellipse([p(50 - r2), p(notch_y - r2), p(50 + r2), p(notch_y + r2)], fill=0)
    visor = ImageChops.subtract(outer, inner)
    # The inside of the visor stays dark, even over the strap.
    img.paste(Image.new("RGBA", (S, S), NAVY), (0, 0), outer)
    img.paste(Image.new("RGBA", (S, S), WHITE), (0, 0), visor)

    # Clock hands in the visor: hour hand white, minute hand amber.
    d = ImageDraw.Draw(img)
    cx, cy = 50.0, (y0 + y1) / 2.0 - 1.0
    width = 7.0 if simple else 5.6

    def hand(angle_deg, length, colour):
        a = math.radians(angle_deg)
        ex, ey = cx + length * math.sin(a), cy - length * math.cos(a)
        d.line([p(cx), p(cy), p(ex), p(ey)], fill=colour, width=p(width))
        r = width / 2.0
        d.ellipse([p(ex - r), p(ey - r), p(ex + r), p(ey + r)], fill=colour)

    hand(62, 17.5 if simple else 16.5, AMBER)
    hand(-58, 11.5 if simple else 11.0, WHITE)
    r = width / 2.0 + 0.9
    d.ellipse([p(cx - r), p(cy - r), p(cx + r), p(cy + r)], fill=WHITE)
    return img

full, small = draw_icon(False), draw_icon(True)
out_png, out_ico = sys.argv[1], sys.argv[2]
full.resize((256, 256), Image.LANCZOS).save(out_png)
sizes = [16, 24, 32, 48, 64, 128, 256]
frames = [(small if s <= 24 else full).resize((s, s), Image.LANCZOS) for s in sizes]
frames[-1].save(out_ico, format="ICO", sizes=[(s, s) for s in sizes], append_images=frames[:-1])
# A sheet to look at every size at once.
sheet = Image.new("RGBA", (760, 300), (200, 205, 212, 255))
x = 10
for f in reversed(frames):
    sheet.paste(f, (x, 20), f)
    x += f.width + 12
sheet.save(sys.argv[3])
