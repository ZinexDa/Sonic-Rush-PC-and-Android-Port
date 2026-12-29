"""Optional real-time test for a local 120 Hz PC and converted disc.

Run directly. This opens six game windows in sequence. Leave the game focused
and avoid physical input while the same scripted movement is replayed.
"""
import argparse
import os
from pathlib import Path
import re
import subprocess
import tempfile


def run(game, disc, root, layout, fast):
    script = ",".join(f"{260+i*4}:RIGHT" for i in range(62))
    folder = root / f"layout-{layout}-fast-{fast}"
    folder.mkdir()
    args = [game, "--data", disc, "--mods", root / "mods",
            "--save", "test.sav", "--max-frames", "606",
            "--screenshot", "screen.bmp", "--auto-pad", script]
    env = dict(os.environ, RUSH_120FPS=str(fast), RUSH_DUAL_SCREEN=str(layout),
               SDL_AUDIODRIVER="dummy")
    result = subprocess.run(args, env=env, cwd=folder, capture_output=True, timeout=100)
    assert result.returncode == 0, result.stderr[-500:]
    log = (folder / "sonicrush.log").read_text(encoding="utf-8", errors="replace")
    assert f"requested={120 if fast else 60} FPS | dual={layout}" in log, log
    assert "Completed 606 frames" in log and "stage z11: load 0" in log, log
    assert "GL error" not in log, log
    samples = re.findall(r"n=300 elapsed=[\d.]+s fps=([\d.]+)", log)
    assert samples, log
    refresh = int(re.search(r"Display refresh=(\d+)", log).group(1))
    moving = re.findall(r"midpoint passes, (\d+) moving vertices", log)
    if fast and refresh >= 115:
        assert moving and any(int(n) > 0 for n in moving), log
    if not fast or 0 < refresh < 115:
        assert not moving, log
    print(f"layout {layout}, high FPS {fast}, display {refresh} Hz, samples {samples}")
    return (folder / "screen.bmp").read_bytes()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("game", type=Path)
    parser.add_argument("disc", type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as folder:
        root = Path(folder)
        mod = root / "mods" / "probe"
        debug = mod / "disc" / "debug"
        debug.mkdir(parents=True)
        (debug / "start.txt").write_bytes(b"0\n")
        (mod / "mod.ini").write_bytes(b"[Mod]\nFormat=1\nId=probe\n")
        (mod.parent / "enabled.txt").write_bytes(b"probe\n")
        frames = []
        for layout in range(3):
            a, b = [run(args.game.resolve(), args.disc.resolve(), root, layout, f)
                    for f in range(2)]
            assert a == b, f"Simulation endpoint changed with high FPS in layout {layout}"
            frames.append(a)
        assert len(set(frames)) == 3, "Expected three distinct layouts"
        print("All three layouts preserve the original simulation endpoint.")


if __name__ == "__main__":
    main()
