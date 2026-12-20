"""Pure fixture tests. Do not access EFI, the running driver, or a user's logs."""
import plistlib
import subprocess
import tempfile
import unittest
from pathlib import Path
from oc_check import BUNDLES, FLAGS, check

ROOT = Path(__file__).parent


class Config(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.p = Path(tmp.name) / "config.plist"
        self.items = []
        self.emu = {}
        self.flags = " ".join(FLAGS)
        for ident, label in BUNDLES.items():
            if label == "ADLHWPScale":
                continue
            self.add(ident, label)

    def add(self, ident, label):
        folder = self.p.parent / "Kexts" / (label + ".kext")
        folder.mkdir(parents=True)
        data = {"CFBundleIdentifier": ident, "CFBundleVersion": "1.2.0"}
        (folder / "Info.plist").write_bytes(plistlib.dumps(data))
        self.items.append(dict(Enabled=True, BundlePath=folder.name, PlistPath="Info.plist",
                               ExecutablePath="", Arch="x86_64", MinKernel="", MaxKernel=""))

    def run_check(self, cpu=False, target="26"):
        config = {"Kernel": {"Add": self.items, "Emulate": self.emu},
                  "NVRAM": {"Add": {"fixture": {"boot-args": self.flags}}}}
        self.p.write_bytes(plistlib.dumps(config))
        return check(self.p, target, cpu)

    def test_boundaries(self):
        self.items[-1]["MaxKernel"] = "24.99.99"
        self.assertFalse(self.run_check(target="15"))
        self.assertTrue(self.run_check())
        self.items[-1].update(MinKernel="25.6.0", MaxKernel="25.6.0")
        self.assertFalse(self.run_check())
        self.assertTrue(self.run_check(target="15"))

    def test_missing_file(self):
        self.items[-1]["ExecutablePath"] = "absent"
        self.assertTrue(self.run_check())

    def test_outside(self):
        self.items[0]["PlistPath"] = "../../config.plist"
        self.assertTrue(self.run_check())

    def test_duplicate(self):
        self.items.append(self.items[-1])
        self.assertTrue(self.run_check())

    def test_order(self):
        self.items.reverse()
        self.assertTrue(self.run_check())

    def test_flags(self):
        self.flags = " ".join(FLAGS[:-1])
        self.assertTrue(self.run_check())

    def test_cpu(self):
        self.assertTrue(self.run_check(cpu=True))
        self.add("local.adlhwp.ADLHWPScale", "ADLHWPScale")
        self.items[-1].update(MinKernel="25.6.0", MaxKernel="25.6.0")
        self.assertTrue(self.run_check(cpu=True))
        self.emu.update(Cpuid1Data=bytes.fromhex("55060a00")+bytes(12),
                        Cpuid1Mask=bytes.fromhex("ffffffff")+bytes(12))
        self.assertFalse(self.run_check(cpu=True))
        self.emu["MaxKernel"] = "24.99.99"
        self.assertTrue(self.run_check(cpu=True))


class Counters(unittest.TestCase):
    def delta(self, after, before="1 2 1 0 0"):
        r = subprocess.run(["awk","-f",ROOT/"delta.awk"], text=True,
                           input=before+"\n"+after+"\n", capture_output=True)
        return r.returncode

    def test_progress(self):
        self.assertEqual(0, self.delta("5 4 3 0 0"))
        self.assertEqual(0, self.delta("5 2 1 0 0"))

    def test_no_binding(self):
        self.assertEqual(1, self.delta("5 0 0 0 0","1 0 0 0 0"))

    def test_errors(self):
        for after in ["1 2 1 0 0","5 4 3 1 0","5 4 3 0 1","0 1 0 0 0","5 4 3 0"]:
            self.assertEqual(1,self.delta(after))

    def test_between_runs(self):
        self.assertEqual(1,self.delta("5 4 3 0 1","1 2 1 0 1"))
        self.assertEqual(1,self.delta("5 4 3 1 0","1 2 1 1 0"))


if __name__ == "__main__":
    unittest.main()
