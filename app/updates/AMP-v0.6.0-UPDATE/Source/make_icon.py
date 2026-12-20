#!/usr/bin/env python3
"""Generate the Alight Motion Portable brand swirl .ico (multi-size)."""
from PIL import Image, ImageDraw, ImageFilter
import math

SS = 4  # supersample factor
BASE = 256
img = Image.new("RGBA", (BASE * SS, BASE * SS), (0, 0, 0, 0))
d = ImageDraw.Draw(img)

TEAL = (0, 224, 208, 255)
TEAL_DIM = (0, 176, 171, 255)
PURPLE = (145, 62, 255, 255)
cx = cy = BASE * SS // 2
R = BASE * SS * 0.40

def spiral_points(r_inner_k=0.16, r_outer_k=1.0, turns=2.2, rot=-1.2, steps=220):
    pts = []
    max_ang = turns * 2 * math.pi
    for i in range(steps + 1):
        k = i / steps
        ang = k * max_ang + rot
        rad = (R * r_inner_k) + (R * (r_outer_k - r_inner_k)) * k
        pts.append((cx + rad * math.cos(ang), cy + rad * math.sin(ang)))
    return pts

# glow layer
glow = Image.new("RGBA", img.size, (0, 0, 0, 0))
gd = ImageDraw.Draw(glow)
gd.line(spiral_points(), fill=(0, 200, 190, 110), width=int(22 * SS), joint="curve")
glow = glow.filter(ImageFilter.GaussianBlur(10 * SS))
img.alpha_composite(glow)

# main spiral (teal), round caps via joint
pts = spiral_points()
d.line(pts, fill=TEAL, width=int(15 * SS), joint="curve")
# cap the ends with circles
for p in (pts[0], pts[-1]):
    rr = 7.5 * SS
    d.ellipse([p[0] - rr, p[1] - rr, p[0] + rr, p[1] + rr], fill=TEAL)

# violet accent arc
arc_r = R * 0.52
box = [cx - arc_r, cy - arc_r, cx + arc_r, cy + arc_r]
d.arc(box, start=30, end=160, fill=PURPLE, width=int(12 * SS))

# tail dot
end = pts[-1]
rr = 10 * SS
d.ellipse([end[0] - rr, end[1] - rr, end[0] + rr, end[1] + rr], fill=TEAL)

img = img.resize((BASE, BASE), Image.LANCZOS)
img.save("/home/z/my-project/build/app.ico",
         sizes=[(256, 256), (128, 128), (64, 64), (48, 48),
                (32, 32), (24, 24), (16, 16)])
print("app.ico written")
