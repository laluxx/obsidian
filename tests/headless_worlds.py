"""headless_worlds — walks into the other worlds and looks around; needs a GPU.

usage: headless_worlds.py build/tests/render-capture
Four captures at once, each judged by what is in the picture.
"""
import subprocess, sys, tempfile, os

W, H = 480, 270
CASES = {
    # Through a corridor on foot; the baths are pale, their water is green-blue.
    "baths": ["--walk", "--frames", "170", "--eye", "15.6,-0.6,8", "--target", "15.6,0.6,-4"],
    "town": ["--walk", "--frames", "170", "--eye", "20.4,-0.6,8", "--target", "20.4,1.2,-4"],
    # Selecting draws handles on top of a thousand meshes. When their slots did
    # not fit, the buffer moved while a recorded frame still used it.
    "handles": ["--edit", "--frames", "40", "--eye", "0.5,0,3", "--target", "0,1,-6", "--select", "Avocado"],
    # Every world has parameters of its own, and home is as one left it.
    "tour": ["--tour", "--frames", "80", "--eye", "0.5,0,6.5", "--target", "0,1,-6"],
}


def mean(pixels, x0, x1, y0, y1):
    total, n = [0, 0, 0], 0
    for y in range(int(y0 * H), int(y1 * H)):
        for x in range(int(x0 * W), int(x1 * W)):
            at = (y * W + x) * 4
            for c in range(3):
                total[c] += pixels[at + c]
            n += 1
    return [t / n for t in total]


with tempfile.TemporaryDirectory() as folder:
    jobs = {}
    for name, extra in CASES.items():
        out = os.path.join(folder, name)
        jobs[name] = (out, subprocess.Popen(
            [sys.argv[1], "--museum", "--size", f"{W}x{H}", *extra, "--output", out],
            stdout=subprocess.PIPE, stderr=subprocess.STDOUT))
    seen, logs = {}, {}
    for name, (out, job) in jobs.items():
        log = job.communicate(timeout=110)[0].decode(errors="replace")
        if job.returncode:
            print(log[-2000:])
            sys.exit(f"{name}: capture failed with {job.returncode}")
        logs[name] = log
        seen[name] = open(out, "rb").read()
        assert len(seen[name]) == W * H * 4, name

r, g, b = mean(seen["baths"], .35, .65, .52, .66)
assert g > 25 and g > r * 1.08 and b > r * 1.02, f"no water in the baths: {r:.0f} {g:.0f} {b:.0f}"
r, g, b = mean(seen["town"], .30, .70, .62, .78)
assert r > 40 and r > g * 1.25 and r > b * 1.05, f"no rose grass: {r:.0f} {g:.0f} {b:.0f}"
assert max(mean(seen["handles"], .1, .6, .2, .8)) > 20, "nothing to edit"
stops = [l.split(": ", 1)[1].replace("|", "").split() for l in logs["tour"].splitlines() if l.startswith("tour ")]
assert len(stops) == 4, f"the tour stopped early: {stops}"
home, town, baths, back = stops
assert home == back, f"home changed meanwhile:\n{home}\n{back}"
alike = [i for i, (a, b) in enumerate(zip(home, town)) if a == b and i]
assert not alike, f"the town shares settings {alike} with the museum"
assert baths != home and baths != town, "the baths look like somewhere else"
print("ok: both corridors lead somewhere, each world has its own look, and handles survive a thousand meshes")
