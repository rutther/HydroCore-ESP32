"""Reject mixed generated fonts before compiling either target."""
import hashlib
import json
from pathlib import Path


def verify_fonts(root, hashes):
    folder = Path(root) / "main/generated"
    stamp = folder / "metrics.txt"
    content = stamp.read_bytes()
    recipe = json.loads(content)
    expected = {"hc16.c", "hc18.c", "hc20.c"}
    if recipe["format"] != 5 or set(recipe["files"]) != expected:
        raise RuntimeError("Incompatible font manifest")
    checks = dict(recipe["files"])
    checks["dictionary.inc"] = recipe["dictionary"]
    checks["metrics.txt"] = hashlib.sha256(content).hexdigest()
    for name, digest in checks.items():
        key = "main/generated/" + name
        if hashes.get(key) != digest or hashlib.sha256((folder/name).read_bytes()).hexdigest() != digest:
            raise RuntimeError("Mixed font generations: " + key)
    # An obsolete local header takes precedence over the component include path.
    if (folder/"metric_font.h").exists():
        raise RuntimeError("Unexpected shadow header in main/generated")

