import struct
import tempfile
import unittest
from pathlib import Path

from tools.gear_catalog import GameFiles, build_catalog, read_report


def field(tag, value):
    return struct.pack("<4sH", tag, len(value)) + value


def record(tag, form, *fields, flags=0):
    payload = b"".join(fields)
    return struct.pack("<4sIII8x", tag, len(payload), flags, form) + payload


class AvatarGearTests(unittest.TestCase):
    def test_complete_snapshot_preserves_slots_headparts_and_weapon_mods(self):
        form = "@Fallout3.esm:B0278"
        header = ["2", "0", "1", "1521248", "0", "0", "0", "@Guns.esp:AB", "5"]
        slots = [form, form] + ["0"] * 18
        state = read_report("\t".join(header + slots + ["@Test.esm:CC", "90210"]))
        self.assertEqual(state["worn"], ["fallout3.esm:0b0278"])
        self.assertEqual(state["weapon_mods"], 5)
        self.assertEqual(state["headparts"], ["test.esm:0000cc"])
        self.assertTrue(state["drawn"])
        with self.assertRaises(ValueError):
            read_report("\t".join(header + slots[:-1] + ["90210"]))
        with self.assertRaises(ValueError):
            read_report("\t".join(header + slots))
        self.assertEqual(read_report("\t".join(["1"] + header[1:8] + slots + ["90210"]))["weapon_mods"], 0)

    def test_winning_overrides_resolve_master_and_linked_armor(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root/"Base.esm").write_bytes(record(b"TES4", 0) +
                record(b"ARMO", 10, field(b"FULL", b"Plain")) + record(b"WEAP", 15))
            (root/"Gear.esp").write_bytes(record(b"TES4", 0, field(b"MAST", b"Base.esm\0")) +
                record(b"ARMO", 10, field(b"FULL", b"Armored"), field(b"BIPL", struct.pack("<I", 0x1000010))) +
                record(b"FLST", 0x1000010, field(b"LNAM", struct.pack("<I", 0x1000011))) +
                record(b"ARMA", 0x1000011, field(b"MODL", b"armor\\gloves.nif")) +
                record(b"WEAP", 15, flags=32) +
                record(b"WEAP", 0x1000020, field(b"MWD5", b"weapons\\custom.nif")))
            items = build_catalog(GameFiles(root, plugins=["Base.esm", "Gear.esp"]))
            armor = items["base.esm:00000a"]
            self.assertEqual(armor["name"], "Armored")
            self.assertEqual(items[armor["addons"]]["entries"], ["gear.esp:000011"])
            self.assertNotIn("base.esm:00000f", items)
            self.assertEqual(items["gear.esp:000020"]["mod_meshes"]["5"], "weapons\\custom.nif")

    def test_profile_resolves_highest_priority_loose_asset(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            profile = root/"profiles/test"
            profile.mkdir(parents=True)
            (profile/"modlist.txt").write_text("+Higher\n-Lower Disabled\n+Lower")
            (profile/"plugins.txt").write_text("FalloutNV.esm\nGear.esp")
            (profile/"loadorder.txt").write_text("FalloutNV.esm\nGear.esp")
            for path in (root/"mods/Higher", root/"mods/Lower", root/"data"):
                (path/"Meshes").mkdir(parents=True)
                (path/"Meshes/Hat.nif").write_bytes(path.name.encode())
            game = GameFiles(root/"data", profile)
            self.assertEqual(game.read("meshes/hat.nif"), b"Higher")
            with self.assertRaises(ValueError):
                game.read("../other-file")
