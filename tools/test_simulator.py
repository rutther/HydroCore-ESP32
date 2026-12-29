"""Offline release check. Frames never leave the temporary case directory."""
import hashlib
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[1]
folder = Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else root / "build-host"
exe = folder / "HydroCore-7B.exe"
for theme in ("dark", "light"):
    for case in ("dark", "ten"):
        taps = (root / f"tests/fixtures/297/{case}.txt").read_text("ascii")
        with tempfile.TemporaryDirectory() as temp:
            work = Path(temp)
            shutil.copyfile(folder / "HC7MAP.BIN", work / "HC7MAP.BIN")
            (work / "taps.txt").write_text(taps, encoding="ascii")
            args = [exe, "--test", "--" + theme]
            if case == "ten":
                args.append("--long")
            subprocess.run(args, cwd=work, check=True, timeout=60,
                           creationflags=subprocess.CREATE_NO_WINDOW)
            frames = sorted(work.glob("*.raw"))
            if len(frames) != len(taps.strip().splitlines()) + 1:
                raise RuntimeError(f"Incomplete frames for {theme} {case}")
            digest = hashlib.sha256()
            for frame in frames:
                data = frame.read_bytes()
                text = frame.with_suffix(".txt").read_text("utf8")
                if len(data) != 1024 * 600 * 2 or not text.strip():
                    raise RuntimeError(frame.name)
                for row in text.splitlines():
                    if row.startswith(("CLIP ", "OVERLAP ", "MISSING ")):
                        raise RuntimeError(f"{frame.name} {row}")
                digest.update(data)
            target, word = ("all", "pH 仪温度") if case == "ten" else ("board", "B22")
            if word not in (work / (target + ".txt")).read_text("utf8"):
                raise RuntimeError(f"Missing {word}")
            print(theme, case, len(frames), digest.hexdigest())

