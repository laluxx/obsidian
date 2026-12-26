"""Draws .github/assets/museum.svg from the museum's own geometry.

usage: readme-plan.py web/build/raw/museum.json > .github/assets/museum.svg
(`make web` writes the JSON.)
"""
import json, sys

data = json.load(open(sys.argv[1]))
S, OX, OY = 17.0, 72.0, 62.0          # pixels per metre, page offset
WEST, SOUTH = -31.8, 18.2
X = lambda z: OX + (SOUTH - z) * S     # north points right
Y = lambda x: OY + (x - WEST) * S
MINT, GOLD = "#8fae7a", "#e2b978"
HALLS = [("Surfaces", 0, 6), ("Light", 6, 10), ("Motion", 10, 14), ("Sound", 14, 17),
         ("Matter", 17, 22), ("Objects", 22, 35), ("Workshop", 35, 42), ("Meadow", 42, 45),
         ("Force", 45, 49), ("Court", 49, 50), ("Liquids", 50, 54), ("Music", 54, 55),
         ("Planets", 55, 56), ("Study", 56, 57), ("Elsewhere", 57, 60)]
LABEL = {"Surfaces": (-5.9, 1.4), "Light": (-3.2, -10.2), "Motion": (-2.7, -19.6), "Sound": (-19.9, -9.9),
         "Matter": (-18.6, -19.3), "Objects": (-6.3, -29.0), "Workshop": (-15.5, -29.0), "Meadow": (17.4, -33),
         "Force": (-10.0, 11.4), "Court": (-12.0, -3.9), "Liquids": (-25.6, 0.4), "Music": (-24.0, -9.6),
         "Planets": (-23.6, -20.6), "Study": (-24.4, -30.6), "Elsewhere": (24.7, 9.4)}
rect = lambda b, extra="": f'<rect x="{X(b[5]):.1f}" y="{Y(b[0]):.1f}" width="{(b[5]-b[2])*S:.1f}" height="{(b[3]-b[0])*S:.1f}"{extra}/>'
boxes = [b for b in data["boxes"] if -350 < b[0] < 350]   # the other worlds are far away
floors = [b for b in boxes if b[4] <= 0.2 and (b[3]-b[0]) * (b[5]-b[2]) > 3 and b[0] < 27]
waters = [[-21.0, 0, -9.0, -10.0, 0, -3.7], [12.6, 0, 11.2, 23.4, 0, 14.4], [3.9, 0, -77.6, 8.9, 0, -58.4]]
walls = [b for b in boxes if b[1] < 0.6 and b[4] > 2.4]
low = [b for b in boxes if b[1] < 0.6 and 0.3 < b[4] <= 2.4]
out = [f'''<svg xmlns="http://www.w3.org/2000/svg" viewBox="60 -8 1720 1044" role="img" aria-labelledby="t d">
  <title id="t">Floor plan of the museum</title>
  <desc id="d">Eight connected halls, Surfaces, Light, Motion, Sound, Matter, Objects, Workshop and Force, a dark wing with four liquids, a music room, a planetarium, a study and a listening room behind it, a nave with a long pool at the end, a court with water, a meadow, and a forecourt with a basin before the house whose three corridors lead to other worlds. Dots mark exhibits.</desc>
  <style>
    .sans {{ font-family: system-ui, -apple-system, "Segoe UI", Helvetica, Arial, sans-serif; }}
    .hall {{ font-size: 21px; font-weight: 600; fill: #f3f0e8; }}
    .n {{ font-size: 18px; fill: #b9b4a8; }}
  </style>
  <clipPath id="c"><rect x="60" y="-8" width="1720" height="1044" rx="20"/></clipPath>
  <g clip-path="url(#c)">
  <path fill="#131211" d="M60 -8h1720v1044H60z"/>
  <path d="M60 {Y(12.4):.0f}H1780V1040H60V{Y(12.4):.0f}z" fill="#1c2618"/>''']
out.append('  <g fill="#2a2723">' + "".join(rect(b) for b in floors) + '</g>')
out.append('  <g fill="#2f7d80">' + "".join(rect(w) for w in waters) + '</g>')
out.append('  <g fill="#57514a">' + "".join(rect(b) for b in low) + '</g>')
out.append('  <g fill="#cfc8ba">' + "".join(rect(b) for b in walls) + '</g>')
dots = []
for name, a, b in HALLS:
    tone = {"Meadow": MINT, "Court": "#c9f0ec", "Liquids": "#7fc4d6", "Music": "#c7a6e6", "Planets": "#9db4ee", "Study": "#d79a6a", "Elsewhere": "#e79aa6"}.get(name, GOLD)
    dots += [f'<circle cx="{X(e["spot"][2]):.1f}" cy="{Y(e["spot"][0]):.1f}" r="6.5" fill="{tone}"/>' for e in data["exhibits"][a:b]]
out.append('  <g>' + "".join(dots) + '</g>')
out.append('  <g class="sans">')
for name, a, b in HALLS:
    x, z = LABEL[name]
    out.append(f'    <text class="hall" x="{X(z):.0f}" y="{Y(x):.0f}">{name}<tspan class="n" dx="9">{b-a}</tspan></text>')
# Rooms without exhibits of their own.
out.append(f'    <text class="hall" x="{X(-39.45):.0f}" y="{Y(-24.6):.0f}">Listening</text>')
out.append(f'    <text class="hall" x="{X(-63.0):.0f}" y="{Y(1.6):.0f}">Nave</text>')
out.append('  </g>\n  </g>\n</svg>')
print("\n".join(out))
