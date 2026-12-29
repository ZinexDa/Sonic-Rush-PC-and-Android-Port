"""Measure the native mixer against a local disc. Discard all audio output."""
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import zipfile


def main(cli, game, disc):
    with tempfile.TemporaryDirectory() as temp:
        root = Path(temp)
        mods = root / "mods"
        archive = root / "start.zip"
        with zipfile.ZipFile(archive, "w") as z:
            z.writestr("mod.ini", "Id=testaudio\nName=Audio test\n")
            z.writestr("disc/debug/start.txt", "0\n")
        for command in [("install", archive), ("enable", "testaudio")]:
            subprocess.check_output([cli, "--mods", mods, *command], cwd=root, timeout=30)

        def levels(music=None, sfx=None, jump=True):
            env = os.environ.copy()
            for name, value in [("RUSH_MUSIC_VOLUME", music), ("RUSH_SFX_VOLUME", sfx)]:
                if value is None:
                    env.pop(name, None)
                else:
                    env[name] = str(value)
            cmd = [game, "--data", disc, "--mods", mods, "--headless", "--max-frames", "310",
                   "--save", root / "test.sav", "--dump-wav", os.devnull]
            if jump:
                cmd += ["--auto-pad", "120:A,180:A,240:A"]
            out = subprocess.check_output(cmd, cwd=root, env=env, timeout=30).decode("utf8", "replace")
            match = re.search(r"audio_dump: .*? RMS ([-\d.]+) dBFS, peak (\d+)", out)
            assert match and "reached 310 frames cleanly" in out, out[-800:]
            return float(match[1]), int(match[2])

        assert levels(0, 0)[1] == 0
        music, sfx = levels(100, 0), levels(0, 100)
        # Jumping should affect only the SFX bus.
        assert levels(100, 0, jump=False) == music
        assert levels(0, 100, jump=False)[0] < sfx[0]
        for full, half in [(music, levels(50, 0)), (sfx, levels(0, 50))]:
            assert full[1] > 0 and abs(half[1] * 2 - full[1]) <= 2, (full, half)
        assert levels() == levels(100, 100) == levels("10x", "-1")
        print("Audio: independent volume, mute, defaults and input validation passed")


if __name__ == "__main__":
    main(*(Path(p).resolve() for p in sys.argv[1:]))
