#!/usr/bin/env python3
"""Exercise the real compiled host: entry invocation, failure, and receipts."""
import json
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory(prefix="obsidian-script-") as temporary:
    directory = Path(temporary)
    image = directory / "frame.rgba"
    receipt = directory / "receipt.json"
    source = root / "tests/monad/headless-script-contract.mon"

    def run(script, frames):
        return subprocess.run(
            [str(root / "obsidian"), "--output", str(image),
             "--script", str(script), "--frames", str(frames),
             "--agent-report", str(receipt), "--width", "64", "--height", "64"],
            cwd=root, text=True, stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT, timeout=60)

    completed = run(source, 3)
    assert completed.returncode == 0, completed.stdout
    assert image.stat().st_size == 64 * 64 * 4
    report = json.loads(receipt.read_text())
    assert report["frames"] == 3, report

    failed = run(source, 4)
    assert failed.returncode != 0, failed.stdout
    assert "frame 3 returned status 17" in failed.stdout, failed.stdout
    assert not receipt.exists(), "failure retained a stale success receipt"

    missing = directory / "missing.mon"
    missing.write_text("(module Main)\n(define (different [x : Int] -> Int) x)\n")
    rejected = run(missing, 1)
    assert rejected.returncode != 0, rejected.stdout
    assert "requires obsidian_script_step" in rejected.stdout, rejected.stdout
    assert not receipt.exists()

print("PASS: headless Monad script frames, guest status, missing entry, receipts")
