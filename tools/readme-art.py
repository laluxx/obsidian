"""Draws the README's diagrams of worlds, water and sound.

usage: readme-art.py .github/assets
Curves are computed, not sketched: waves from their dispersion, rays from
Snell's law, pitches from Minnaert's.
"""
import math, random, sys

OUT = sys.argv[1]
BG, CARD, CREAM, TEXT, GOLD, DUST = "#1b1814", "#26211b", "#faf6ee", "#cdc3b3", "#e2b978", "#8a7a62"
AQUA, DEEP, ROSE, INK = "#7fd0cf", "#17474d", "#e79aa6", "#6a2f74"
SANS = 'system-ui, -apple-system, "Segoe UI", Helvetica, Arial, sans-serif'
MONO = 'ui-monospace, SFMono-Regular, "JetBrains Mono", Menlo, Consolas, monospace'


def page(name, w, h, title, desc, body, css="", defs=""):
    open(f"{OUT}/{name}.svg", "w").write(f'''<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {w} {h}" role="img" aria-labelledby="t d">
  <title id="t">{title}</title>
  <desc id="d">{desc}</desc>
  <style>
    text {{ font-family: {SANS}; }}
    .h {{ font-size: 26px; font-weight: 650; fill: {CREAM}; }}
    .p {{ font-size: 20px; fill: {TEXT}; }}
    .m {{ font-family: {MONO}; }}
    {css}
    @media (prefers-reduced-motion: reduce) {{ * {{ animation: none !important; }} }}
  </style>
  <defs><clipPath id="page"><rect width="{w}" height="{h}" rx="20"/></clipPath>{defs}</defs>
  <g clip-path="url(#page)">
  <rect width="{w}" height="{h}" fill="{BG}"/>
{body}
  </g>
</svg>
''')


def curve(points):
    return "M" + "L".join(f"{x:.1f} {y:.1f}" for x, y in points)


def swell(x, period, parts, seed=0):
    """Periodic in `period`, so that sliding by it is seamless."""
    r = random.Random(seed)
    return sum(a * math.sin(2 * math.pi * k * x / period + r.random() * 6.28) for k, a in parts)


def sea(y, period, width, parts, seed, floor):
    pts = [(x, y + swell(x, period, parts, seed)) for x in range(0, width + period + 1, 10)]
    return curve(pts) + f"V{floor}H0z"


def text(x, y, s, cls="p", extra=""):
    return f'  <text class="{cls}" x="{x}" y="{y}"{extra}>{s}</text>'


# ---- hero
shard = "M250 6L356 58L392 166L344 292L226 404L118 304L96 196L148 70z"
facets = [("M250 6L148 70L268 86z", "#4a2e12"), ("M250 6L268 86L356 58z", "#2a1c0e"), ("M148 70L96 196L206 176z", "#392410"),
          ("M148 70L206 176L268 86z", "#8a5a24"), ("M268 86L206 176L300 200z", "#3a2712"), ("M268 86L300 200L356 58z", "#1d140c"),
          ("M356 58L300 200L392 166z", "#5a3a18"), ("M96 196L118 304L206 176z", "#1c130b"), ("M206 176L118 304L226 404z", "#2e1f10"),
          ("M206 176L226 404L300 200z", "#6b4419"), ("M300 200L226 404L344 292z", "#23180d"), ("M300 200L344 292L392 166z", "#412a13")]
stone = "".join(f'<path d="{d}" fill="{c}"/>' for d, c in facets)
body = [f'  <rect width="1280" height="460" fill="url(#air)"/>',
        f'  <g transform="translate(812 28) rotate(4 244 205)" stroke="#0c0b0a" stroke-linejoin="round">{stone}<g clip-path="url(#s)" stroke="none"><path class="sweep" d="M0 -20h80l110 460h-80z" fill="{CREAM}" opacity=".2"/></g></g>']
for i, (y, parts, period, color, op, sec) in enumerate([
        (322, [(1, 7), (2, 4), (5, 1.6)], 640, "#2b6f74", .75, 23), (344, [(1, 6), (3, 3.4), (7, 1.2)], 640, "#1f575d", .82, 17),
        (374, [(2, 5), (3, 3), (8, 1.1)], 640, DEEP, .92, 12)]):
    body.append(f'  <path class="w" style="animation-duration:{sec}s" d="{sea(y, period, 1280, parts, i, 470)}" fill="{color}" opacity="{op}"/>')
    pts = [(x, y + swell(x, period, parts, i)) for x in range(0, 1921, 10)]
    body.append(f'  <path class="w" style="animation-duration:{sec}s" d="{curve(pts)}" fill="none" stroke="{AQUA}" stroke-width="1.6" opacity="{.6 - .12 * i:.2f}"/>')
body += [f'  <text x="58" y="184" font-size="136" font-weight="700" letter-spacing="-5" fill="{CREAM}">Obsidian</text>',
         f'  <text x="66" y="238" font-size="28" fill="#e6d8c0">An engine that draws, simulates and sounds a world,</text>',
         f'  <text x="66" y="275" font-size="28" fill="#e6d8c0">and lets you rewrite it while you stand in it.</text>']
page("hero", 1280, 460, "Obsidian", "The Obsidian wordmark beside a shard of black volcanic glass, half sunk in moving water.", "\n".join(body),
     ".w { animation: drift linear infinite; } @keyframes drift { to { transform: translateX(-640px) } } .sweep { animation: sweep 9s ease-in-out infinite; } @keyframes sweep { 0%, 20% { transform: translateX(-240px) } 80%, 100% { transform: translateX(520px) } }",
     f'<clipPath id="s"><path d="{shard}"/></clipPath><linearGradient id="air" x2="0" y2="1"><stop offset="0" stop-color="{BG}"/><stop offset="1" stop-color="#3a2a22"/></linearGradient>')

# ---- start
body = [f'  <rect x="40" y="38" width="1200" height="184" rx="14" fill="#100e0c" stroke="#3a3127"/>',
        "".join(f'<circle cx="{70 + 24 * i}" cy="66" r="6.5" fill="{c}"/>' for i, c in enumerate(["#c8644a", GOLD, "#8fae7a"])),
        f'  <text class="m" x="68" y="152" font-size="35" fill="{CREAM}"><tspan fill="#8fd3ae">$</tspan> make clean <tspan fill="{GOLD}">&amp;&amp;</tspan> make <tspan fill="{GOLD}">&amp;&amp;</tspan> ./obsidian --museum <tspan class="caret" fill="{GOLD}">▋</tspan></text>']
for x, head, line in [(68, "make clean", "forgets old objects, keeps Jolt"), (478, "make", "builds the engine and its shaders"),
                      (868, "./obsidian --museum", "opens the doors")]:
    body += [f'  <path d="M{x} 262h36" stroke="{GOLD}" stroke-width="4" stroke-linecap="round"/>', text(x, 300, head, "h"), text(x, 331, line)]
page("start", 1280, 366, "Start here", "In a terminal: make clean, then make, then ./obsidian --museum.", "\n".join(body),
     ".caret { animation: blink 1.2s steps(1) infinite; } @keyframes blink { 50% { opacity: 0 } }")

# ---- worlds
def frame(x, w, fill, inner, i):
    return f'  <g transform="translate({x} 40)"><clipPath id="f{i}"><rect width="{w}" height="300" rx="14"/></clipPath><g clip-path="url(#f{i})"><rect width="{w}" height="300" fill="{fill}"/>{inner}</g></g>'

W = 372
# the baths, in one-point perspective
cx, cy = W / 2, 118
def persp(x, y, z):
    s = 1 / z
    return cx + x * 170 * s, cy - y * 170 * s
def quad(a, b, c, d, fill, extra=""):
    return "<path d=\"" + curve([persp(*p) for p in (a, b, c, d)]) + f'z" fill="{fill}"{extra}/>'
bath = [quad((-1.6, 1.1, 1), (1.6, 1.1, 1), (1.6, 1.1, 5), (-1.6, 1.1, 5), "#b9c6c2"), quad((-1.6, 1.1, 1), (-1.6, 1.1, 5), (-1.6, -.8, 5), (-1.6, -.8, 1), "#d5dedb"),
        quad((1.6, 1.1, 1), (1.6, 1.1, 5), (1.6, -.8, 5), (1.6, -.8, 1), "#c4d0cc"), quad((-1.6, 1.1, 5), (1.6, 1.1, 5), (1.6, -.8, 5), (-1.6, -.8, 5), "#e4ebe8"),
        quad((-1.6, -.8, 1), (1.6, -.8, 1), (1.6, -.8, 5), (-1.6, -.8, 5), "#4fa3a4"), quad((-.35, .35, 5), (.35, .35, 5), (.35, -.8, 5), (-.35, -.8, 5), "#1d5a60")]
for z in (1.7, 2.6, 3.7):
    bath.append(quad((-1.1, 1.1, z), (1.1, 1.1, z), (1.1, 1.1, z + .35), (-1.1, 1.1, z + .35), "#fbfdf6"))
for k in range(1, 13):
    z = 1 / (1 / 1 + (1 / 5 - 1) * k / 13)
    for side in (-1.6, 1.6):
        a, b = persp(side, 1.1, z), persp(side, -.8, z)
        bath.append(f'<path d="M{a[0]:.1f} {a[1]:.1f}V{b[1]:.1f}" stroke="#8fa39f" stroke-width=".7" opacity=".7"/>')
for z in (4.0, 3.0, 2.1):
    for side in (-1, 1):
        bath.append(quad((side * .95, 1.1, z), (side * 1.2, 1.1, z), (side * 1.2, -.8, z), (side * .95, -.8, z), "#eef3f0" if side < 0 else "#dbe4e0"))
        bath.append(quad((side * .95, -.8, z), (side * 1.2, -.8, z), (side * 1.2, -1.45, z), (side * .95, -1.45, z), "#a9d3d0", ' opacity=".45"'))
bath.append(f'<rect y="253" width="{W}" height="47" fill="#4fa3a4"/>')
for i in range(9):
    y = 215 + i * 10
    pts = [(x, y + 1.8 * math.sin(x * .05 + i * 1.9) + math.sin(x * .13 + i)) for x in range(0, W + 1, 12)]
    bath.append(f'<path d="{curve(pts)}" fill="none" stroke="#c9f0ec" stroke-width="{.8 + i * .12:.1f}" opacity=".45"/>')
bath.append(f'<ellipse cx="236" cy="247" rx="17" ry="4" fill="#1d5a60" opacity=".5"/><circle cx="236" cy="232" r="16" fill="#c9402e"/><circle cx="230" cy="226" r="5" fill="#f0a595" opacity=".8"/>')

# the museum
hall = [f'<rect width="{W}" height="300" fill="#a9c6dd"/><path d="M0 186C60 172 130 196 210 178S330 170 {W} 184V300H0z" fill="#7d9b5c"/>',
        '<path d="M34 88H300L338 104H20z" fill="#efe8dc"/><path d="M20 104H338V116H20z" fill="#d6ccbc"/><path d="M34 116H214V212H34z" fill="#cfc5b6"/><path d="M34 116L78 116L122 212H72z" fill="#f7efdf" opacity=".8"/>']
hall += [f'<rect x="{x}" y="116" width="9" height="98" fill="#f4eee3"/>' for x in (232, 272, 312)]
hall += ['<path d="M14 212H346V222H14zM6 222H354V232H6z" fill="#e2d9ca"/>',
         "".join(f'<circle cx="{52 + i * 15}" cy="{138 + j * 15}" r="6" fill="{c}"/>' for j, c in enumerate(["#d3a546", "#b9bcbf", "#bf7d63"]) for i in range(4)),
         '<rect x="152" y="180" width="24" height="32" fill="#efe8dc"/><path d="M164 154c8 0 11 12 11 18s-5 8-11 8-11-2-11-8 3-18 11-18z" fill="#40592c"/>']
r = random.Random(4)
hall += [f'<path d="M{(x := r.uniform(-4, W)):.0f} 302q{r.uniform(-7, 7):.0f} -{(h := r.uniform(18, 58)) / 2:.0f} {r.uniform(-9, 12):.0f} -{h:.0f}" stroke="{r.choice(["#4f7a35", "#6b9544", "#3d642b", "#8bb05a"])}" stroke-width="2.4" fill="none"/>' for _ in range(120)]

# the town
town = [f'<rect width="{W}" height="300" fill="url(#dusk)"/>',
        f'<g transform="translate(74 66)"><g fill="none" stroke="#f6d3cf" stroke-width="3" opacity=".75" transform="rotate(20)"><path d="M-62 0A62 13 0 0 1 62 0"/></g><circle r="34" fill="#e9c6d2"/><path d="M-10 -32A34 34 0 0 1 -10 32A46 46 0 0 0 -10 -32z" fill="#f8e6df" opacity=".8"/><g fill="none" stroke="#f6d3cf" stroke-width="3" transform="rotate(20)"><path d="M-62 0A62 13 0 0 0 62 0"/></g></g>',
        '<path d="M150 58q22 -16 44 -4q26 -14 46 4q34 -6 48 10H130q4 -10 20 -10zM250 116q20 -10 36 -2q20 -8 44 6h-96z" fill="#f7cdbb" opacity=".55"/>',
        f'<path d="M0 206H{W}V260H0z" fill="#7d86a8"/>',
        "".join(f'<path d="M{r.uniform(0, W):.0f} {y}h{r.uniform(14, 46):.0f}" stroke="#f3c3b4" stroke-width="1.6" opacity=".7"/>' for y in range(210, 236, 4) for _ in range(5)),
        f'<path d="M0 262C50 226 110 236 160 226S300 206 {W} 236V300H0z" fill="#d97f8f"/>']
def house(x, y, w, h, roof, brick):
    e = 7
    return (f'<g stroke="{INK}" stroke-width="2" stroke-linejoin="round"><path d="M{x} {y}V{y - h}L{x + w / 2} {y - h - roof}L{x + w} {y - h}V{y}z" fill="#f0c6c0"/>'
            f'<path d="M{x - e} {y - h + 5}L{x + w / 2} {y - h - roof - 6}L{x + w + e} {y - h + 5}" fill="none" stroke="#7fa3b4" stroke-width="6"/>'
            f'<path d="M{x} {y - brick}h{w * .6:.0f}v{brick * .5:.0f}h{w * .25:.0f}v{brick * .5:.0f}H{x}z" fill="#c2687f" stroke-width="1"/>'
            f'<rect x="{x + w / 2 - 6:.0f}" y="{y - h * .72:.0f}" width="12" height="20" fill="#4c7485"/></g>')
town += [house(236, 238, 44, 92, 34, 26), house(206, 240, 38, 62, 26, 18), house(276, 238, 58, 122, 44, 34), house(170, 244, 42, 48, 24, 14),
         f'<path d="M196 262V234H262V262z" fill="#ecbcb8" stroke="{INK}" stroke-width="2"/>',
         "".join(f'<path d="M{150 + i * 9} {264 - i * 4}h10v4" fill="none" stroke="{INK}" stroke-width="2"/>' for i in range(6))]
town += [f'<path d="M{(x := r.uniform(-4, W)):.0f} 302q{r.uniform(-7, 7):.0f} -{(h := r.uniform(14, 46)) / 2:.0f} {r.uniform(-9, 12):.0f} -{h:.0f}" stroke="{r.choice(["#f2b3ae", "#c9596f", "#e58d97", "#8f3a58"])}" stroke-width="2.4" fill="none"/>' for _ in range(130)]

xs = (40, 454, 868)
body = [frame(xs[0], W, "#cfd9d5", "".join(bath), 0), frame(xs[1], W, "#a9c6dd", "".join(hall), 1), frame(xs[2], W, "#e6a59f", "".join(town), 2)]
for x, way in ((433, -1), (847, 1)):
    body.append(f'  <circle cx="{x}" cy="190" r="25" fill="{BG}" stroke="{GOLD}" stroke-width="2.5"/><path class="go{"l" if way < 0 else "r"}" d="M{x - 9 * way} 190h{18 * way}m{-7 * way} -7l{7 * way} 7l{-7 * way} 7" fill="none" stroke="{GOLD}" stroke-width="3" stroke-linecap="round" stroke-linejoin="round"/>')
for x, a, b, c in [(xs[0], "The baths", "Tiled rooms, half under water,", "and nobody there"), (xs[1], "The museum", "Eight halls, a court and a meadow;", "everything has a button"),
                   (xs[2], "The rose town", "An island with a sky, a sea", "and a grass of its own")]:
    body += [text(x + 4, 384, a, "h"), text(x + 4, 414, b), text(x + 4, 440, c)]
# after dark: a black hall with lamps over still water
wide, lamps = (xs[2] + W - xs[0] - 28) / 2, []
for row in range(9):
    far = 1.0 / (1.0 + .42 * (8 - row))
    for i in range(-14, 15):
        x = wide / 2 + (i + r.uniform(-.25, .25)) * 118 * far
        up = (62 + r.uniform(-22, 22)) * far * 1.25
        if not 6 < x < wide - 6 or abs(x - wide / 2) < 30 * far:
            continue
        size, lit = 1.4 + 6.5 * far, .25 + .75 * (.5 + .5 * math.sin(i * .55 + row * .8))
        lamps.append(f'<circle cx="{x:.1f}" cy="{112 - up:.1f}" r="{size:.1f}" fill="#ffd9a0" opacity="{lit:.2f}"/><circle cx="{x:.1f}" cy="{112 + up:.1f}" r="{size:.1f}" fill="#d08a45" opacity="{lit * .28:.2f}"/>')
mid = wide / 2
dark = (f'<rect width="{wide}" height="220" fill="#08080a"/>' + "".join(lamps) + f'<path d="M{mid - 10} 116h20L{mid + 86} 220H{mid - 86}z" fill="#141210"/>'
        f'<path d="M{mid - 10} 116L{mid - 86} 220M{mid + 10} 116L{mid + 86} 220" stroke="#e2a65c" stroke-width="2"/><circle cx="{mid}" cy="98" r="17" fill="#08080a" stroke="#ffe3b8" stroke-width="2.5"/>')
body.append(f'  <g transform="translate({xs[0]} 476)"><clipPath id="f3"><rect width="{wide}" height="220" rx="14"/></clipPath><g clip-path="url(#f3)">{dark}</g></g>')
# the soft world: one distance field, drawn as the contour of the same smooth minimum the engine uses
def melt(a, b, k):
    h = max(k - abs(a - b), 0) / k
    return min(a, b) - h * h * k / 4
def soft(x, y):
    d = 158 + 9 * math.sin(x * .021) + 4 * math.sin(x * .057 + 1) - y         # land
    d = melt(d, abs(math.hypot(x - 190, y - 150) - 62) - 9, 26)               # a ring
    d = melt(d, abs(math.hypot(x - 318, y - 158) - 40) - 7, 22)
    for i in range(7):                                                        # a stalk and its fruit
        d = melt(d, math.hypot(x - 455 - 7 * math.sin(i * .9), y - 150 + 14 * i) - 13 + i * .8, 16)
    d = melt(d, math.hypot(x - 460, y - 46) - 19, 10)
    d = melt(d, math.hypot(x - 90, y - 78) - 22, 14)                          # something thrown
    return max(d, 26 - math.hypot(x - 386, y - 172))                          # something dug
def contour(level, step=4):
    parts = []
    N = lambda a, b, p, q: (p[0] + (q[0] - p[0]) * (level - a) / (b - a), p[1] + (q[1] - p[1]) * (level - a) / (b - a))
    grid = {(i, j): -soft(i * step, j * step) for i in range(int(wide / step) + 2) for j in range(int(220 / step) + 2)}
    for (i, j), a in grid.items():
        if (i + 1, j + 1) not in grid:
            continue
        c = [(i, j), (i + 1, j), (i + 1, j + 1), (i, j + 1)]
        cut = [N(grid[c[k]], grid[c[(k + 1) % 4]], [v * step for v in c[k]], [v * step for v in c[(k + 1) % 4]])
               for k in range(4) if (grid[c[k]] < level) != (grid[c[(k + 1) % 4]] < level)]
        for k in range(0, len(cut) - 1, 2):
            parts.append(f"M{cut[k][0]:.1f} {cut[k][1]:.1f}L{cut[k + 1][0]:.1f} {cut[k + 1][1]:.1f}")
    return "".join(parts)
fill = []
for y in range(0, 220, 4):                                                    # filled in runs, coloured by height
    x = 0
    while x < wide:
        if soft(x, y + 2) < 0:
            a = x
            while x < wide and soft(x, y + 2) < 0: x += 2
            fill.append(f"M{a} {y}h{x - a}v4.4h-{x - a}z")
        x += 2
body.append(f'  <g transform="translate({xs[0] + wide + 28} 476)"><clipPath id="f4"><rect width="{wide}" height="220" rx="14"/></clipPath><g clip-path="url(#f4)">'
            f'<rect width="{wide}" height="220" fill="url(#noon)"/><circle cx="392" cy="70" r="58" fill="#e6b9a4" opacity=".55"/><path d="M340 58q60 -20 108 6M336 78q60 14 112 2" stroke="#b9788a" stroke-width="5" fill="none" opacity=".4"/>'
            f'<path d="{"".join(fill)}" fill="url(#clay)"/>' + "".join(f'<path d="{contour(q)}" fill="none" stroke="#fff3dc" stroke-width="{w}" opacity="{o}"/>' for q, w, o in ((0, 2.6, .95), (9, 1.2, .5), (18, 1.2, .34), (27, 1.2, .22))) + '</g></g>')
right = xs[0] + wide + 28
body += [text(xs[0] + 4, 740, "After dark", "h"), text(xs[0] + 4, 770, "Beams that are strings, and two hundred lamps"),
         text(right + 4, 740, "The soft world", "h"), text(right + 4, 770, "One shape, all of it: what you throw becomes ground")]
page("worlds", 1280, 804, "Five worlds, four corridors", "The museum in the middle; dark corridors lead to the flooded baths, to the rose town on its island, to a hall of lamps over black water, and to a world made of one soft shape.",
     "\n".join(body), ".gol { animation: l 2.4s ease-in-out infinite; } .gor { animation: r 2.4s ease-in-out infinite; } @keyframes l { 50% { transform: translateX(-4px) } } @keyframes r { 50% { transform: translateX(4px) } }",
     '<linearGradient id="noon" x2="0" y2="1"><stop offset="0" stop-color="#4d6a83"/><stop offset="1" stop-color="#d9a98a"/></linearGradient><linearGradient id="clay" gradientUnits="userSpaceOnUse" x1="0" y1="30" x2="0" y2="215"><stop offset="0" stop-color="#e8b23c"/><stop offset=".45" stop-color="#d9566f"/><stop offset=".75" stop-color="#c87a3c"/><stop offset="1" stop-color="#7d4522"/></linearGradient><linearGradient id="dusk" x2="0" y2="1"><stop offset="0" stop-color="#6f76b0"/><stop offset=".42" stop-color="#b987ae"/><stop offset=".72" stop-color="#eeb09b"/></linearGradient>')

# ---- water, cut open
H, LEVEL, FLOOR, L, R = 600, 212, 472, 40, 846
parts = [(2, 7.0), (3, 4.5), (7, 1.7)]
high = lambda x: LEVEL + swell(x - L, R - L, parts, 3)
rays, land = [], []
sun = math.radians(24)
for i in range(130):
    x0 = L - 60 + i * 7.2
    x = x0
    for _ in range(6):
        x = x0 + math.tan(sun) * (high(min(max(x, L), R)) - 60)
    if not L + 2 < x < R - 2:
        continue
    y, slope = high(x), (high(x + .5) - high(x - .5))
    normal = math.atan(slope)          # the surface leans; so does its normal
    into = sun + normal
    bent = math.asin(math.sin(into) / 1.333) - normal
    down = x + math.tan(bent) * (FLOOR - y)
    if L < down < R:
        land.append(down)
        if i % 3 == 0:
            rays.append(f'<path d="M{x - math.tan(sun) * (y - 40):.1f} 40L{x:.1f} {y:.1f}" opacity=".20"/><path d="M{x:.1f} {y:.1f}L{down:.1f} {FLOOR}" opacity=".42"/>')
light = []
for k in range(int((R - L) / 6)):
    x = L + 3 + 6 * k
    glow = sum(math.exp(-((x - q) / 6) ** 2) for q in land)
    light.append(f'<rect x="{x - 3:.0f}" y="{FLOOR}" width="6.3" height="10" fill="#fff3c9" opacity="{min(glow / 3.6, 1):.2f}"/>')
surface = [(x, high(x)) for x in range(L, R + 1, 4)]
bx = 598; by = high(bx)
body = [f'  <clipPath id="tank"><rect x="{L}" y="40" width="{R - L}" height="{FLOOR + 40 - 40}" rx="14"/></clipPath>',
        f'  <g clip-path="url(#tank)"><rect x="{L}" y="40" width="{R - L}" height="{FLOOR}" fill="#2a2420"/>',
        f'    <path d="{curve(surface)}V{FLOOR}H{L}z" fill="url(#depth)"/>', f'    <rect x="{L}" y="{FLOOR}" width="{R - L}" height="60" fill="#b9ab93"/>',
        f'    <g stroke="#fff3c9" stroke-width="1.8" fill="none">{"".join(rays)}</g>{"".join(light)}',
        f'    <path d="{curve(surface)}" fill="none" stroke="#e8fffb" stroke-width="3"/>',
        f'    <circle cx="{bx}" cy="{by - 19:.0f}" r="28" fill="#c9402e"/><circle cx="{bx - 9}" cy="{by - 29:.0f}" r="8" fill="#f0a595" opacity=".7"/>',
        "".join(f'<circle class="b" style="animation-delay:-{d}s" cx="{x}" cy="{y}" r="{q}" fill="none" stroke="#dffaf6" stroke-width="2"/>' for x, y, q, d in [(712, 420, 9, 0), (730, 392, 5, 1.1), (704, 356, 13, 2.0), (724, 322, 7, .6), (709, 290, 4, 1.6)]),
        "  </g>"]
def mark(n, x, y):
    return f'  <circle cx="{x}" cy="{y:.0f}" r="15" fill="{BG}" stroke="{GOLD}" stroke-width="2"/><text x="{x}" y="{y + 6:.0f}" text-anchor="middle" font-size="17" font-weight="700" fill="{GOLD}">{n}</text>'
for n, (x, y) in enumerate([(140, high(140) - 26), (268, 96), (380, FLOOR + 5), (bx + 48, by - 32), (752, 356), (106, 380)], 1):
    body.append(mark(n, x, y))
for n, (a, b) in enumerate([("Waves", "each length at its own true speed"), ("Light bends in", "exact Fresnel, then refraction"), ("Caustics", "lit where rays really land"),
                            ("Things float", "and push the water back"), ("Bubbles ring", "their size is their pitch"), ("Colour of depth", "red goes first, metre by metre")], 1):
    y = 66 + (n - 1) * 77
    body += [mark(n, 896, y), text(926, y + 4, a, "h"), text(926, y + 32, b)]
page("water", 1280, 552, "Water, cut open", "A tank in section. Sunlight refracts at computed waves and gathers into bright lines on the floor, a ball floats, bubbles rise. Six labels name what is simulated.",
     "\n".join(body), ".b { animation: rise 3.4s ease-in infinite; } @keyframes rise { from { transform: translateY(30px); opacity: 0 } 30% { opacity: 1 } to { transform: translateY(-60px); opacity: 0 } }",
     f'<linearGradient id="depth" x2="0" y2="1"><stop offset="0" stop-color="#6cc5c4"/><stop offset="1" stop-color="#14555f"/></linearGradient>')

# ---- sound of a bubble
hz = lambda mm: 3.26 / (mm * 1e-3)      # Minnaert, in water at the surface
X = lambda mm: 92 + (math.log10(mm) + .52) / 1.82 * 560
Y = lambda f: 352 - (math.log10(f) - 2) / 2.12 * 272
body = [f'  <rect x="40" y="34" width="640" height="404" rx="14" fill="{CARD}"/>', text(64, 74, "Small bubbles sing high", "h")]
for f, name in [(200, "200 Hz"), (1000, "1 kHz"), (5000, "5 kHz")]:
    body.append(f'  <path d="M92 {Y(f):.1f}H652" stroke="#3b332a"/>' + text(98, round(Y(f) - 7), name, "p", f' style="font-size:17px;fill:{DUST}"'))
body.append(f'  <path d="{curve([(X(m), Y(hz(m))) for m in (.4, 20)])}" stroke="{AQUA}" stroke-width="4" stroke-linecap="round"/>')
for mm, name, dx, dy, anchor in [(1, "raindrop", 18, -10, "start"), (3, "dripping tap", 20, -10, "start"), (14, "a dropped stone", -34, 12, "end")]:
    q = 5 + 2.1 * mm ** .85
    body.append(f'  <circle cx="{X(mm):.1f}" cy="{Y(hz(mm)):.1f}" r="{q:.1f}" fill="#1f575d" stroke="#dffaf6" stroke-width="2.5"/>' +
                text(round(X(mm) + dx), round(Y(hz(mm)) + dy), name, "p", f' text-anchor="{anchor}"'))
for mm in (1, 3, 10):
    body.append(text(round(X(mm)), 392, f"{mm} mm", "p", f' text-anchor="middle" style="font-size:17px;fill:{DUST}"'))
body.append(text(372, 421, "radius of the bubble", "p", ' text-anchor="middle" style="font-size:17px"'))
wave = [(740 + i * .47, 146 - 62 * math.exp(-i / 230) * math.sin(i * (.105 + i * 2.2e-5)) * min(i / 12, 1)) for i in range(0, 1001)]
body += [f'  <rect x="712" y="34" width="528" height="404" rx="14" fill="{CARD}"/>', text(736, 74, "One drop, computed", "h"),
         f'  <path d="{curve(wave)}" fill="none" stroke="{AQUA}" stroke-width="2.6"/>']
for i, (a, b) in enumerate([("Strike", "a click, from the speed of the fall"), ("Cavity", "closes, and pinches off a bubble"), ("Ring", "at its pitch, rising as it nears the air"),
                            ("Room", "answers from the walls around it")]):
    y = 258 + i * 44
    body.append(f'  <circle cx="746" cy="{y - 6}" r="5" fill="{GOLD}"/><text x="764" y="{y}" class="p"><tspan fill="{CREAM}" font-weight="650">{a}</tspan>  {b}</text>')
page("sound", 1280, 472, "How water is synthesised", "Left: the pitch of a bubble falls as its radius grows, from raindrops above three kilohertz to a dropped stone near two hundred hertz. Right: the decaying ring of one drop and its four stages.", "\n".join(body))
