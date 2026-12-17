#!/usr/bin/env python3
"""Draw the VIGIL app icon (256x256): violet pulse V with an upward arrow and amber alert dot."""
import math
from PIL import Image, ImageDraw, ImageFilter

S = 4                 # supersample
N = 256 * S

BG_TOP = (14, 13, 20)
BG_BOT = (27, 16, 48)
VIOLET_DARK = (107, 52, 219)
VIOLET_LIGHT = (169, 139, 255)
AMBER = (255, 176, 32)


def lerp(a, b, t):
    return tuple(int(a[i] + (b[i] - a[i]) * t) for i in range(3))


def main():
    # background vertical gradient
    img = Image.new("RGB", (N, N), BG_TOP)
    px = img.load()
    for y in range(N):
        c = lerp(BG_TOP, BG_BOT, y / N)
        for x in range(N):
            px[x, y] = c

    # radial violet glow around upper centre
    glow = Image.new("RGB", (N, N), (0, 0, 0))
    gd = ImageDraw.Draw(glow)
    cx, cy = int(N * 0.52), int(N * 0.42)
    for r in range(int(N * 0.55), 0, -8):
        t = 1 - r / (N * 0.55)
        v = int(70 * (t ** 2))
        gd.ellipse([cx - r, cy - r, cx + r, cy + r], fill=(v // 2, v // 4, v))
    img = Image.blend(img, Image.blend(img, glow, 0.55), 0.75)

    # subtle radar rings
    rings = Image.new("RGBA", (N, N), (0, 0, 0, 0))
    rd = ImageDraw.Draw(rings)
    rcx, rcy = N // 2, int(N * 0.56)
    for i, f in enumerate((0.20, 0.31, 0.42)):
        r = int(N * f)
        rd.ellipse([rcx - r, rcy - r, rcx + r, rcy + r], outline=(143, 107, 255, 40 - i * 8), width=2 * S)
    img = Image.alpha_composite(img.convert("RGBA"), rings)

    # pulse path: lead-in -> ECG blip -> V valley -> up the right arm with arrowhead
    pts = [
        (0.13, 0.36), (0.22, 0.36), (0.26, 0.29), (0.30, 0.44), (0.34, 0.36),
        (0.50, 0.72), (0.655, 0.40), (0.655, 0.175),
    ]
    pts = [(x * N, y * N) for x, y in pts]
    # arrowhead
    tip = pts[-1]
    base = (pts[-1][0], pts[-1][1] + N * 0.115)
    head = [tip, (base[0] - N * 0.085, base[1]), (base[0] + N * 0.085, base[1])]

    W = int(N * 0.062)          # stroke width
    stroke = Image.new("RGBA", (N, N), (0, 0, 0, 0))
    sd = ImageDraw.Draw(stroke)
    segs = list(zip(pts[:-1], pts[1:]))
    n = len(segs)
    for i, (a, b) in enumerate(segs):
        sd.line([a, b], fill=VIOLET_LIGHT + (255,), width=W)
    for p in pts:
        sd.ellipse([p[0] - W / 2, p[1] - W / 2, p[0] + W / 2, p[1] + W / 2], fill=VIOLET_LIGHT + (255,))
    sd.polygon(head, fill=VIOLET_LIGHT + (255,))
    # recolor with gradient dark->light along y
    grad = Image.new("RGBA", (N, N))
    gp = grad.load()
    for y in range(N):
        c = lerp(VIOLET_DARK, VIOLET_LIGHT, min(1.0, max(0.0, (y - N * 0.15) / (N * 0.60))))
        for x in range(N):
            gp[x, y] = c + (255,)
    stroke = Image.composite(grad, Image.new("RGBA", (N, N), (0, 0, 0, 0)), stroke.split()[3])

    # glows
    for radius, alpha, gain in ((N * 0.045, 255, 1.0), (N * 0.016, 200, 0.9)):
        g = stroke.filter(ImageFilter.GaussianBlur(radius))
        a = g.split()[3].point(lambda v, al=alpha: int(v * al / 255))
        g.putalpha(a)
        img = Image.alpha_composite(img, g)
    img = Image.alpha_composite(img, stroke)

    # amber alert dot at the arrow tip region (upper right)
    dot = Image.new("RGBA", (N, N), (0, 0, 0, 0))
    dd = ImageDraw.Draw(dot)
    dx, dy, dr = int(N * 0.655), int(N * 0.150), int(N * 0.070)
    dd.ellipse([dx - dr, dy - dr, dx + dr, dy + dr], fill=AMBER + (255,))
    halo = dot.filter(ImageFilter.GaussianBlur(N * 0.030))
    img = Image.alpha_composite(img, halo)
    img = Image.alpha_composite(img, dot)
    # inner highlight
    hl = Image.new("RGBA", (N, N), (0, 0, 0, 0))
    hd = ImageDraw.Draw(hl)
    hr = int(dr * 0.45)
    hd.ellipse([dx - hr - dr * 0.2, dy - hr - dr * 0.2, dx + hr - dr * 0.2, dy + hr - dr * 0.2], fill=(255, 236, 180, 150))
    hl = hl.filter(ImageFilter.GaussianBlur(N * 0.006))
    img = Image.alpha_composite(img, hl)

    out = img.convert("RGB").resize((256, 256), Image.LANCZOS)
    out.save("assets/vigil.png", optimize=True)
    out.resize((512, 512), Image.NEAREST).save("shots/icon_preview.png")
    print("wrote assets/vigil.png")


if __name__ == "__main__":
    main()
