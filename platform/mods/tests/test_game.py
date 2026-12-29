"""Optional integration test. Reads a local imported disc, never changes it."""
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import zipfile


def packed(pak, name):
    key = 0x811C9DC5
    for c in name.encode():
        key = ((key ^ c) * 0x01000193) & 0xffffffff
    with pak.open("rb") as f:
        magic, version, count, dirs = struct.unpack("<4sIII", f.read(16))
        assert (magic, version) == (b"SPAK", 1)
        f.seek(64 * dirs, 1)
        for _ in range(count):
            h, offset, length = struct.unpack("<III", f.read(12))
            if h == key:
                f.seek(offset)
                return f.read(length)
    raise ValueError(name)


def main(cli, game, disc):
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        mods = root / "Моды"
        args = ["--mods", mods]
        resource = "sprites/act__ac_itm_ring/palettes.bin"
        palette = packed(disc / "data.pak", resource)
        assert packed(disc / "objects/stage00.pak", resource) == palette
        archive = root / "test.zip"
        with zipfile.ZipFile(archive, "w", zipfile.ZIP_DEFLATED) as z:
            z.writestr("mod.ini", 'Id=check\nName=Test "1"\n')
            z.writestr("disc/debug/start.txt", "0\n")
            z.writestr("disc/" + resource, palette)
            z.write(disc / "zonefx/zonefx.bin", "disc/zonefx/zonefx.bin")

        def run(*command):
            return subprocess.check_output(command, cwd=root, timeout=45).decode("utf8", "replace")

        run(cli, *args, "install", archive)
        run(cli, *args, "enable", "check")
        assert json.loads(run(cli, *args, "list-json"))[0]["name"] == 'Test "1"'
        cmd = [game, *args, "--data", disc, "--headless", "--max-frames", "10",
               "--trace-mods", "--save", root / "test.sav"]
        log = run(*cmd)
        for s in ("mods: file /cd/debug/start.txt", "mods: file /cd/zonefx/zonefx.bin",
                  "mods: pak /cd/" + resource, "stage z11: load 0", "reached 10 frames cleanly"):
            assert s in log, log
        current = root / "sonicrush.log"
        previous = root / "sonicrush.previous.log"
        report = current.read_text(encoding="utf8")
        assert report.startswith("Sonic Rush diagnostics v1\n")
        assert "mods: check" in report and "stage z11: load 0" in report, report
        assert "p95=" in report and "Session ended" in report, report
        assert not any(s in report for s in (str(root), str(disc), "test.sav", " -> ")), report
        base = run(*cmd, "--no-mods")
        assert "mods:" not in base and "debug start" not in base and "reached 10 frames cleanly" in base, base
        assert previous.read_text(encoding="utf8") == report
        assert "mods=bypassed" in current.read_text(encoding="utf8")
        # The real attract sequence visits the menus and two other stages first.
        # Loading z21 directly doesn't expose stale PAL4 rows from the UI.
        demo = run(game, "--no-mods", "--data", disc, "--save", root / "demo.sav",
                   "--headless", "--max-frames", "11000")
        assert "reached 11000 frames cleanly" in demo, demo[-1000:]
        result = current.read_text(encoding="utf8")
        assert "Scene z21 blaze" in result and "water tint banks ok" in result, result
        assert "water tint banks MISSING" not in result and "GL error" not in result, result
        report = previous.read_text(encoding="utf8")
        current.write_text("unrelated file", encoding="utf8")
        run(*cmd, "--no-mods")
        assert current.read_text(encoding="utf8") == "unrelated file"
        assert previous.read_text(encoding="utf8") == report
        print("Game: mod overrides, safe mode and diagnostic log rotation passed")


if __name__ == "__main__":
    main(*(Path(p).resolve() for p in sys.argv[1:]))
