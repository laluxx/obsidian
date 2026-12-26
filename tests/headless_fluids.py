"""headless_fluids — breaks four dams, waits, and measures; needs a GPU.

usage: headless_fluids.py build/tests/render-capture
Nothing may be lost or squeezed, liquids come to rest, thick ones first, and
steel lies at the bottom of honey while it swims in mercury.
"""
import re, subprocess, sys, tempfile, os

ROOM = ["--eye", "-25.9,0.1,-1.6", "--target", "-25.9,1.2,-7"]


def run(folder, name, frames, *extra):
    return subprocess.Popen([sys.argv[1], "--museum", "--size", "320x180", "--frames", str(frames), *ROOM, *extra,
                             "--output", os.path.join(folder, name)], stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            env={**os.environ, "OBSIDIAN_TANKS_AWAKE": "1"})  # those out of sight would rest


def tanks(job):
    log = job.communicate(timeout=110)[0].decode(errors="replace")
    assert job.returncode == 0, log[-2000:]
    found = re.findall(r"tank (\d): fill ([\d.]+) level ([\d.]+) speed ([\d.]+) ball ([-\d.]+)", log)
    assert len(found) == 4, log[-2000:]
    return [tuple(map(float, t[1:])) for t in found]


with tempfile.TemporaryDirectory() as folder:
    jobs = [run(folder, "early", 45), run(folder, "late", 1500, "--drop-steel")]
    early, late = map(tanks, jobs)

names = ["water", "honey", "lava", "mercury"]
for name, (fill, level, speed, _) in zip(names, early):
    assert speed > 0.12, f"the dam of {name} did not break: {speed}"
for name, (fill, level, speed, _) in zip(names, late):
    # Wet cells are counted whole, so a level is known to a layer of 34.
    assert abs(level - fill) < 1 / 34, f"{name} fills {level:.3f} of its tank, not {fill:.3f}"
    assert speed < 0.12, f"{name} never came to rest: {speed}"
assert late[1][2] < early[1][2] / 4, "honey still flows"
for i in (0, 1, 2):
    assert 0 < late[i][3] < 0.13, f"steel does not lie at the bottom of {names[i]}: {late[i][3]}"
assert 0.25 < late[3][3] < 0.33, f"steel does not float at rest on mercury: {late[3][3]}"
assert late[3][2] < 0.04, f"mercury is still being stirred: {late[3][2]}"
print("ok: " + ", ".join(f"{n} {t[1] / t[0]:.0%}" for n, t in zip(names, late)) + " of what was poured in")
