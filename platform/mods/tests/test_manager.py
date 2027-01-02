"""Run with python test_manager.py <path-to-srdc_mod_cli>. No disc assets required."""
import json
from pathlib import Path
import stat
import subprocess
import sys
import tempfile
import unittest
import zipfile


RESOURCE = "/cd/ui/example.bin"
HBX = "/cd/objects/hbx/test.hbx"


def package(mod_id, payload):
    return {
        "mod.ini": f"[Mod]\nId={mod_id}\nName=Мод {mod_id}\nVersion=1.0\n".encode(),
        "disc/ui/example.bin": payload,
    }


def folder(path, files):
    for name, data in files.items():
        dest = path / name
        dest.parent.mkdir(parents=True, exist_ok=True)
        dest.write_bytes(data)
    return path


class ModManager(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.base = Path(tmp.name)
        self.mods = self.base / "Моды"

    def cli(self, *args, ok=True):
        result = subprocess.run([CLI, "--mods", self.mods, *args], cwd=self.base,
                                capture_output=True, timeout=15)
        # A crash or termination by signal is never an expected rejection.
        self.assertTrue(result.returncode == 0 if ok else 0 < result.returncode < 128, result)
        return result.stdout.decode("utf-8").strip()

    def resolved(self, resource=RESOURCE):
        return Path(self.cli("resolve", resource)).read_bytes()

    def test_priority_and_persistence(self):
        self.cli("list")
        source = folder(self.base / "Папка", package("one", b"first"))
        archive = self.base / "Архив.zip"
        files = package("two", b"second")
        files["disc/objects/hbx/test.hbx"] = b"hitbox"
        with zipfile.ZipFile(archive, "w", zipfile.ZIP_DEFLATED) as z:
            for name, data in files.items():
                z.writestr("Обёртка/" + name, data)

        self.assertIn("one", self.cli("install", source))
        self.assertIn("two", self.cli("install", archive))
        (source / "disc/ui/example.bin").write_bytes(b"changed")
        archive.unlink()
        self.assertIn("Мод two", self.cli("list"))
        self.cli("resolve", RESOURCE, ok=False)
        self.cli("enable", "one")
        self.assertEqual(self.resolved(), b"first")
        self.cli("order", "one", "two")
        a, b = json.loads(self.cli("list-json"))
        self.assertEqual((a["id"], a["files"], a["shadowed"]), ("one", 1, 0))
        self.assertEqual((b["id"], b["files"], b["shadowed"]), ("two", 2, 1))
        self.assertEqual(self.resolved(), b"first")
        self.assertEqual(self.resolved(HBX), b"hitbox")
        self.cli("order", "two", "one")
        self.cli("order", "one", "missing", ok=False)
        self.cli("order", "one", "one", ok=False)
        self.assertEqual(self.resolved(), b"second")
        self.cli("disable", "two")
        self.assertEqual(self.resolved(), b"first")
        self.cli("resolve", HBX, ok=False)
        self.cli("order", "two", "one")
        self.cli("remove", "two")
        self.assertEqual(self.resolved(), b"first")
        self.cli("order")
        self.cli("resolve", RESOURCE, ok=False)
        self.cli("remove", "one")
        self.assertEqual((source / "disc/ui/example.bin").read_bytes(), b"changed")

    def test_import_installed_folder(self):
        files = package("sample", b"model")
        files[".sr-installed"] = b"old-id"
        source = folder(self.base / "source", files)
        self.cli("install", source)
        installed = self.mods / "sample"
        self.assertEqual((installed / ".sr-installed").read_bytes(), b"sample")
        self.cli("enable", "sample")
        self.cli("install", installed, ok=False)
        self.assertEqual(self.resolved(), b"model")
        self.cli("remove", "sample")
        self.assertEqual((source / ".sr-installed").read_bytes(), b"old-id")
        self.assertFalse(installed.exists())

        (source / "disc/ui/.sr-installed").write_bytes(b"nested")
        self.cli("install", source, ok=False)

    def test_manual_folder_and_invalid_input(self):
        manual = folder(self.mods / "Вручную", package("manual", b"original"))
        self.cli("enable", "manual")
        self.cli("remove", "manual", ok=False)
        self.assertTrue((manual / "mod.ini").exists())
        for path in ("ui/example.bin", "/cd/../ui/example.bin", "/cd/ui/../ui/example.bin"):
            self.cli("resolve", path, ok=False)
        for bad_id in ("../invalid", "bad id", "a" * 64):
            with self.subTest(id=bad_id):
                path = folder(self.base / "bad", package(bad_id, b"invalid"))
                self.cli("install", path, ok=False)
                self.cli("remove", bad_id, ok=False)
        self.assertEqual(self.resolved(), b"original")

    def test_broken_active_mod_does_not_hide_lower_priority(self):
        preferred = folder(self.mods / "A", package("a", b"top"))
        folder(self.mods / "B", package("b", b"fallback"))
        self.cli("order", "a", "b")
        self.assertEqual(self.resolved("/cd/UI/Example.bin"), b"top")
        (preferred / "mod.ini").write_bytes(b"Id=a\nName=\xff")
        self.assertEqual(self.resolved(), b"fallback")
        self.assertEqual(json.loads(self.cli("list-json"))[0]["id"], "b")

    def test_duplicate_ids_and_corrupt_order(self):
        folder(self.mods / "one", package("same", b"a"))
        folder(self.mods / "two", package("same", b"b"))
        self.cli("enable", "same", ok=False)
        self.assertTrue(all(m["error"] for m in json.loads(self.cli("list-json"))))
        (self.mods / "enabled.txt").write_bytes(b"../bad\n")
        self.cli("list", ok=False)
        self.cli("order")
        self.assertEqual((self.mods / "enabled.txt").read_bytes(), b"")

    def test_metadata_and_wrong_format(self):
        files = package("test", b"x")
        files["mod.ini"] = '\ufeff[Mod]\r\nId=test\r\nName=Кольца "1" 💫\r\n'.encode()
        self.cli("install", folder(self.base / "original", files))
        info = json.loads(self.cli("list-json"))[0]
        self.assertEqual(info["name"], 'Кольца "1" 💫')
        self.assertEqual((info["format"], info["gameplay"]), (1, False))
        files["mod.ini"] = b"[Mod]\nFormat=99\nId=other\n"
        self.cli("install", folder(self.base / "unknown", files), ok=False)
        self.assertEqual(len(json.loads(self.cli("list-json"))), 1)

    def test_format2_gameplay_mods(self):
        # Empty mods dir returns inactive defaults.
        defaults = json.loads(self.cli("gameplay"))
        self.assertFalse(defaults["active"])
        self.assertFalse(defaults["super_enabled"])
        self.assertTrue(defaults["super_require_clear"])
        self.assertEqual(defaults["super_ring_cost"], 50)
        self.assertEqual(defaults["super_ring_drain"], 60)
        self.assertEqual(defaults["super_speed_mult"], 135)
        self.assertEqual(defaults["super_jump_mult"], 115)
        self.assertTrue(defaults["super_allow_bosses"])
        self.assertTrue(defaults["super_invincible"])
        self.assertEqual(defaults["super_trigger"], "any")
        self.assertEqual((defaults["phys_top_mult"], defaults["phys_accel_mult"], defaults["phys_jump_mult"]),
                         (100, 100, 100))

        # Format 2 gameplay-only mod (no disc/ directory) with mixed case.
        super_mod = folder(self.base / "gp_super", {
            "mod.ini": (
                b"[mod]\nformat=2\nid=super_pack\nname=Super Pack\n"
                b"[superform]\nenabled=TRUE\nringcost=35\nringdrainframes=90\n"
                b"trigger=LR\nrequireclear=0\n"
                b"[moveset]\nairboost=1\n"
                b"[physics]\ntopspeedmult=120\n"
            ),
        })
        self.cli("install", super_mod)
        self.cli("enable", "super_pack")
        entry = json.loads(self.cli("list-json"))[0]
        self.assertEqual((entry["id"], entry["format"], entry["gameplay"], entry["files"]),
                         ("super_pack", 2, True, 0))
        gp = json.loads(self.cli("gameplay"))
        self.assertTrue(gp["active"])
        self.assertTrue(gp["super_enabled"])
        self.assertFalse(gp["super_require_clear"])
        self.assertEqual((gp["super_ring_cost"], gp["super_ring_drain"], gp["super_trigger"]), (35, 90, "lr"))
        self.assertTrue(gp["air_boost"])
        self.assertEqual(gp["phys_top_mult"], 120)

        # Higher-priority Format 2 mod overrides overlapping keys; Format=2 placed after [QoL].
        override_mod = folder(self.base / "gp_override", {
            "mod.ini": (
                b"[QoL]\nSpecialStageRetry=true\n"
                b"[SuperForm]\nRingCost=25\nTrigger=select\n"
                b"[Moveset]\nStomp=true\n"
                b"[Mod]\nId=tweak_pack\nFormat=2\n"
            ),
        })
        self.cli("install", override_mod)
        self.cli("order", "tweak_pack", "super_pack")
        merged = json.loads(self.cli("gameplay"))
        self.assertTrue(merged["active"])
        self.assertTrue(merged["super_enabled"])          # from super_pack
        self.assertFalse(merged["super_require_clear"])   # from super_pack
        self.assertEqual(merged["super_ring_cost"], 25)   # overridden by tweak_pack
        self.assertEqual(merged["super_ring_drain"], 90)  # from super_pack
        self.assertEqual(merged["super_trigger"], "select")  # overridden by tweak_pack
        self.assertTrue(merged["air_boost"])              # from super_pack
        self.assertTrue(merged["stomp"])                  # from tweak_pack
        self.assertFalse(merged["homing_rush"])           # default
        self.assertTrue(merged["special_stage_retry"])    # from tweak_pack
        self.assertEqual(merged["phys_top_mult"], 120)    # from super_pack

        # Reversing order flips conflicting fields back to super_pack.
        self.cli("order", "super_pack", "tweak_pack")
        flipped = json.loads(self.cli("gameplay"))
        self.assertEqual((flipped["super_ring_cost"], flipped["super_trigger"]), (35, "lr"))
        self.assertTrue(flipped["special_stage_retry"])
        self.assertTrue(flipped["stomp"])

        # Higher-priority explicit disable overrides super_enabled and leaves active=false if alone.
        disable_mod = folder(self.base / "gp_disable", {
            "mod.ini": b"[Mod]\nFormat=2\nId=no_super\n[SuperForm]\nEnabled=false\n",
            "disc/ui/example.bin": b"override",
        })
        self.cli("install", disable_mod)
        self.cli("order", "no_super", "super_pack")
        disabled_gp = json.loads(self.cli("gameplay"))
        self.assertFalse(disabled_gp["super_enabled"])
        self.assertTrue(disabled_gp["air_boost"])
        self.assertTrue(disabled_gp["active"])

        # Reject invalid Format 1/2 packages.
        bad_cases = {
            "fmt1_gameplay": b"[Mod]\nFormat=1\nId=bad\n[SuperForm]\nEnabled=true\n",
            "omitted_fmt_gameplay": b"[Mod]\nId=bad\n[Moveset]\nStomp=true\n",
            "fmt0": b"[Mod]\nFormat=0\nId=bad\n[SuperForm]\nEnabled=true\n",
            "fmt3": b"[Mod]\nFormat=3\nId=bad\n[SuperForm]\nEnabled=true\n",
            "unknown_section": b"[Mod]\nFormat=2\nId=bad\n[Audio]\nVolume=50\n",
            "unknown_key": b"[Mod]\nFormat=2\nId=bad\n[Moveset]\nDoubleJump=true\n",
            "repeated_key": b"[Mod]\nFormat=2\nId=bad\n[SuperForm]\nEnabled=true\nEnabled=false\n",
            "bad_bool": b"[Mod]\nFormat=2\nId=bad\n[SuperForm]\nEnabled=yes\n",
            "bad_trigger": b"[Mod]\nFormat=2\nId=bad\n[SuperForm]\nTrigger=start\n",
            "ring_cost_low": b"[Mod]\nFormat=2\nId=bad\n[SuperForm]\nRingCost=0\n",
            "ring_cost_high": b"[Mod]\nFormat=2\nId=bad\n[SuperForm]\nRingCost=1000\n",
            "drain_low": b"[Mod]\nFormat=2\nId=bad\n[SuperForm]\nRingDrainFrames=14\n",
            "speed_high": b"[Mod]\nFormat=2\nId=bad\n[SuperForm]\nSpeedMult=201\n",
            "jump_high": b"[Mod]\nFormat=2\nId=bad\n[SuperForm]\nJumpMult=161\n",
            "phys_low": b"[Mod]\nFormat=2\nId=bad\n[Physics]\nTopSpeedMult=49\n",
            "phys_high": b"[Mod]\nFormat=2\nId=bad\n[Physics]\nAccelMult=201\n",
            "int_junk": b"[Mod]\nFormat=2\nId=bad\n[Physics]\nJumpMult=100x\n",
            "empty_inactive": b"[Mod]\nFormat=2\nId=bad\n[SuperForm]\nEnabled=false\n",
            "empty_cost_only": b"[Mod]\nFormat=2\nId=bad\n[SuperForm]\nRingCost=40\n",
        }
        for name, ini in bad_cases.items():
            with self.subTest(case=name):
                self.cli("install", folder(self.base / f"bad_{name}", {"mod.ini": ini}), ok=False)

        # Empty disc/ with no active gameplay rules must also be rejected.
        empty_disc = self.base / "bad_empty_disc"
        (empty_disc / "disc").mkdir(parents=True)
        (empty_disc / "mod.ini").write_bytes(b"[Mod]\nFormat=2\nId=bad\n[Physics]\nTopSpeedMult=100\n")
        self.cli("install", empty_disc, ok=False)

    def test_reject_bad_archives_without_partial_installs(self):
        archive = self.base / "package.zip"
        with zipfile.ZipFile(archive, "w") as z:
            for name, data in package("stable", b"original").items():
                z.writestr(name, data)
        self.cli("install", archive)
        self.cli("enable", "stable")
        before = set(self.mods.iterdir())
        link = zipfile.ZipInfo("disc/ui/link.bin")
        link.create_system = 3
        link.external_attr = (stat.S_IFLNK | 0o777) << 16
        for extra in ("../../escaped.bin", "disc/ui/NUL.txt", "disc/ui/a:stream",
                      "disc/ui/file. ", "disc/ui/" + "a" * 512, "disc/ui/EXAMPLE.bin",
                      "disc/" + "a/" * 32 + "b", "disc/ui/code.dll", "disc/sonicrush.sav",
                      "disc/player/physics.bin", ".sr-installed", link, "crc", "truncated"):
            with self.subTest(extra=extra):
                with zipfile.ZipFile(archive, "w") as z:
                    for name, data in package("broken", b"test-crc").items():
                        z.writestr(name, data)
                    if extra not in ("crc", "truncated"):
                        z.writestr(extra, b"example.bin")
                if extra == "crc":
                    archive.write_bytes(archive.read_bytes().replace(b"test-crc", b"bad-data"))
                if extra == "truncated":
                    archive.write_bytes(archive.read_bytes()[:-1])
                self.cli("install", archive, ok=False)
                self.assertEqual(set(self.mods.iterdir()), before)
                self.assertFalse((self.base / "escaped.bin").exists())
        self.assertEqual(self.resolved(), b"original")


if __name__ == "__main__":
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    CLI = Path(sys.argv.pop(1)).resolve()
    unittest.main()
