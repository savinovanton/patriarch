import importlib.util
import subprocess
import tempfile
import unittest
import zipfile
from pathlib import Path


SCRIPT = Path(__file__).resolve().parents[2] / "tools" / "package_alpha.py"
spec = importlib.util.spec_from_file_location("package_alpha", SCRIPT)
package_alpha = importlib.util.module_from_spec(spec)
spec.loader.exec_module(package_alpha)


class PackageAlphaTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        folder = Path(tmp.name).resolve()
        self.repo = folder / "Source checkout"
        self.repo.mkdir()
        self.exe = folder / "build" / "Release" / "patriarch_spike.exe"
        self.manifest = self.exe.with_name("patriarch-portable-runtime.txt")
        self.map_dir = folder / "Map input"
        self.stage = folder / "Portable Game"
        self.archive = folder / "Alpha.zip"
        self.write(self.exe, b"MZfake executable")
        self.write(self.map_dir / "physical.pmd", b"PMD2physical")
        self.write(self.map_dir / "provinces.pmd", b"PMD2provinces")
        self.write(self.map_dir / "build-config.json", b"not part of the map")
        self.write(folder / "build" / "Release" / "patriarch_spike.pdb", b"symbols")
        self.payload = {
            "LICENSE": "LICENSE",
            "data-sources/geodata.manifest.json": "data-sources/geodata.manifest.json",
            "apps/spike/event-demo-data/events/demo.pd": "event-demo-data/events/demo.pd",
            "apps/spike/teaser-data/loc/ru/teaser.pd": "teaser-data/loc/ru/teaser.pd",
            "apps/spike/ui/menu.rml": "ui/menu.rml",
            "assets/LICENSES.csv": "assets/LICENSES.csv",
            "assets/fonts/pt-serif/OFL.txt": "assets/fonts/pt-serif/OFL.txt",
            "assets/audio/music/before-the-council.opus": "assets/audio/music/before-the-council.opus",
            "assets/audio/music/beyond-the-river.opus": "assets/audio/music/beyond-the-river.opus",
            "assets/audio/sfx/pause.wav": "assets/audio/sfx/pause.wav",
            "data/loc/ru/ui.pd": "data/loc/ru/ui.pd",
            "data/ui/theme.pd": "data/ui/theme.pd",
            "src/engine/shaders/terrain.hlsl": "shaders/terrain.hlsl",
        }
        for source in self.payload:
            self.write(self.repo / source, source.encode())
        subprocess.run(["git", "init", "-q"], cwd=self.repo, check=True)
        subprocess.run(["git", "add", "--", *self.payload], cwd=self.repo, check=True)
        self.write(self.repo / "data" / "local-settings.json", b"private fixture")
        self.write(self.repo / "saves" / "private-save.psv", b"private fixture")
        share = folder / "Installed ports" / "share"
        for port in package_alpha.VCPKG_NOTICES:
            self.write(share / port / "copyright", port.encode())
        self.dlls = [folder / "VC redistributable" / name for name in ("msvcp140.dll", "vcruntime140.dll")]
        for dll in self.dlls:
            self.write(dll, dll.name.encode())
        self.write(self.manifest, "\n".join(["Release", str(share), *map(str, self.dlls)]).encode())

    @staticmethod
    def write(path, content):
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(content)

    def package(self):
        package_alpha.package(self.exe, self.map_dir, self.stage, self.archive, self.repo)

    def test_stages_and_archives_the_same_portable_tree(self):
        self.package()
        expected = {target: source.encode() for source, target in self.payload.items()}
        expected.update({f"licenses/vcpkg/{port}.txt": port.encode() for port in package_alpha.VCPKG_NOTICES})
        expected.update({dll.name: dll.name.encode() for dll in self.dlls})
        expected.update({
            "PATRIARCH.exe": b"MZfake executable",
            "map/physical.pmd": b"PMD2physical",
            "map/provinces.pmd": b"PMD2provinces",
        })
        with zipfile.ZipFile(self.archive) as zipped:
            self.assertEqual(zipped.namelist(), sorted(expected))
            for name, content in expected.items():
                self.assertEqual(zipped.read(name), content)
                self.assertEqual((self.stage / name).read_bytes(), content)
        staged = {path.relative_to(self.stage).as_posix() for path in self.stage.rglob("*") if path.is_file()}
        self.assertEqual(staged, set(expected))

    def test_rejects_bad_map_before_creating_outputs(self):
        (self.map_dir / "provinces.pmd").write_bytes(b"PMD1wrong format")
        with self.assertRaisesRegex(ValueError, "provinces.pmd"):
            self.package()
        self.assertFalse(self.stage.exists())
        self.assertFalse(self.archive.exists())

    def test_rejects_debug_build(self):
        self.manifest.write_text(self.manifest.read_text(encoding="utf-8").replace("Release", "Debug"), encoding="utf-8")
        with self.assertRaisesRegex(ValueError, "Release or RelWithDebInfo"):
            self.package()
        self.assertFalse(self.stage.exists())
        self.assertFalse(self.archive.exists())

    def test_preserves_existing_output(self):
        self.archive.write_bytes(b"existing package")
        with self.assertRaises(FileExistsError):
            self.package()
        self.assertEqual(self.archive.read_bytes(), b"existing package")
        self.assertFalse(self.stage.exists())

    def test_requires_runtime_dlls(self):
        self.dlls[0].unlink()
        with self.assertRaisesRegex(FileNotFoundError, "msvcp140.dll"):
            self.package()
        self.assertFalse(self.stage.exists())
        self.assertFalse(self.archive.exists())


if __name__ == "__main__":
    unittest.main()
