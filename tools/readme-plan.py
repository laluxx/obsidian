"""Draws .github/assets/museum.svg from the museum's own geometry.

usage: readme-plan.py web/build/raw/museum.json > .github/assets/museum.svg
(`make web` writes the JSON.)
"""
import json, sys

data = json.load(open(sys.argv[1]))
S, OX, OY = 17.0, 72.0, 62.0          # pixels per metre, page offset
WEST, SOUTH = -23.6, 6.0
X = lambda z: OX + (SOUTH - z) * S     # north points right
Y = lambda x: OY + (x - WEST) * S
MINT, GOLD = "#8fae7a", "#e2b978"
HALLS = [("Surfaces", 0, 6), ("Light", 6, 10), ("Motion", 10, 14), ("Sound", 14, 17),
         ("Matter", 17, 22), ("Objects", 22, 35), ("Workshop", 38, 42), ("Meadow", 42, 45)]
LABEL = {"Surfaces": (-6.5, 1.4), "Light": (-3.2, -10.2), "Motion": (-2.7, -19.6), "Sound": (-19.9, -9.9),
         "Matter": (-18.6, -19.3), "Objects": (-6.3, -29.0), "Workshop": (-15.5, -29.0), "Meadow": (17.4, -33)}
rect = lambda b, extra="": f'<rect x="{X(b[5]):.1f}" y="{Y(b[0]):.1f}" width="{(b[5]-b[2])*S:.1f}" height="{(b[3]-b[0])*S:.1f}"{extra}/>'
boxes = data["boxes"]
floors = [b for b in boxes if b[4] <= 0.2 and (b[3]-b[0]) * (b[5]-b[2]) > 3 and b[0] < 20]
walls = [b for b in boxes if b[1] < 0.6 and b[4] > 2.4]
low = [b for b in boxes if b[1] < 0.6 and 0.3 < b[4] <= 2.4]
out = [f'''<svg xmlns="http://www.w3.org/2000/svg" viewBox="96 50 860 846" role="img" aria-labelledby="t d">
  <title id="t">Floor plan of the museum</title>
  <desc id="d">Seven connected halls, Surfaces, Light, Motion, Sound, Matter, Objects and Workshop, beside a grass meadow. Dots mark 42 exhibits.</desc>
  <style>
    .sans {{ font-family: system-ui, -apple-system, "Segoe UI", Helvetica, Arial, sans-serif; }}
    .hall {{ font-size: 21px; font-weight: 600; fill: #f3f0e8; }}
    .n {{ font-size: 18px; fill: #b9b4a8; }}
  </style>
  <clipPath id="c"><rect x="96" y="50" width="860" height="846" rx="20"/></clipPath>
  <g clip-path="url(#c)">
  <path fill="#131211" d="M96 50h860v846H96z"/>
  <path d="M96 {Y(12.4):.0f}H956V900H96V{Y(12.4):.0f}z" fill="#1c2618"/>''']
out.append('  <g fill="#2a2723">' + "".join(rect(b) for b in floors) + '</g>')
out.append('  <g fill="#57514a">' + "".join(rect(b) for b in low) + '</g>')
out.append('  <g fill="#cfc8ba">' + "".join(rect(b) for b in walls) + '</g>')
dots = []
for name, a, b in HALLS:
    tone = MINT if name == "Meadow" else GOLD
    dots += [f'<circle cx="{X(e["spot"][2]):.1f}" cy="{Y(e["spot"][0]):.1f}" r="6.5" fill="{tone}"/>' for e in data["exhibits"][a:b]]
out.append('  <g>' + "".join(dots) + '</g>')
out.append('  <g class="sans">')
for name, a, b in HALLS:
    x, z = LABEL[name]
    out.append(f'    <text class="hall" x="{X(z):.0f}" y="{Y(x):.0f}">{name}<tspan class="n" dx="9">{b-a}</tspan></text>')
out.append('  </g>\n  </g>\n</svg>')
print("\n".join(out))
