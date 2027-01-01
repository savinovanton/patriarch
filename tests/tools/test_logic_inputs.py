import contextlib
import importlib.util
import io
import json
from pathlib import Path
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch


SCRIPT = Path(__file__).resolve().parents[2] / "tools" / "logic_inputs.py"
spec = importlib.util.spec_from_file_location("logic_inputs", SCRIPT)
inputs = importlib.util.module_from_spec(spec)
spec.loader.exec_module(inputs)
REVISION = "a" * 40
IDENTITY = "12345-2"


class LogicInputsTest(unittest.TestCase):
    def setUp(self):
        scratch = tempfile.TemporaryDirectory()
        self.addCleanup(scratch.cleanup)
        self.root = Path(scratch.name)
        self.artifact = self.root / "artifact"
        self.producer = self.make_build("producer")
        self.consumer = self.make_build("consumer")
        revision = patch.object(inputs, "revision", return_value=REVISION)
        revision.start()
        self.addCleanup(revision.stop)
        output = contextlib.redirect_stdout(io.StringIO())
        output.__enter__()
        self.addCleanup(output.__exit__, None, None, None)

    def make_build(self, name):
        source = self.root / name
        build = source / "out" / "win-msvc-logic"
        build.mkdir(parents=True)
        compiler = source / "cl.exe"
        compiler.write_bytes(b"the same actual compiler binary")
        package = build / "vcpkg_installed"
        lines = ["schema=1", "configuration=RelWithDebInfo", f"source_dir={source.as_posix()}",
                 f"build_dir={build.as_posix()}", f"package_dir={package.as_posix()}",
                 f"compiler_path={compiler.as_posix()}",
                 "setting=CMAKE_CXX_COMPILER_ID|MSVC",
                 "setting=CMAKE_CXX_COMPILER_VERSION|19.44.35222.0",
                 "setting=CMAKE_GENERATOR|Visual Studio 17 2022", "setting=CMAKE_GENERATOR_PLATFORM|x64",
                 "setting=CMAKE_CXX_FLAGS|/DWIN32 /D_WINDOWS /W3 /GR /EHsc",
                 "setting=CMAKE_CXX_FLAGS_RELWITHDEBINFO|/O2 /Ob1 /DNDEBUG /Zi",
                 f'setting=patriarch_tests.COMPILE_DEFINITIONS|PATRIARCH_SOURCE_DIR="{source.as_posix()}"',
                 "setting=zstd.INTERFACE_INCLUDE_DIRECTORIES|"
                 f"{package.as_posix()}/x64-windows-static-md/include"]
        for kind, target, relative in [
                ("library", "patriarch_core", "src/core/RelWithDebInfo/patriarch_core.lib"),
                ("object", "patriarch_sim_runtime", "src/sim/patriarch_sim_runtime.dir/RelWithDebInfo/save.obj"),
                ("pdb", "patriarch_sim_runtime", "logic-input-pdb/RelWithDebInfo/patriarch_sim_runtime.pdb"),
                ("library", "zstd::libzstd_static", "vcpkg_installed/x64-windows-static-md/lib/zstd.lib")]:
            path = build / relative
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes((kind + target).encode())
            lines.append(f"file={kind}|{target}|{path.as_posix()}")
        (build / inputs.INVENTORY).write_text("\n".join(lines) + "\n", encoding="utf-8")
        return build

    def pack(self):
        inputs.pack(self.producer, self.artifact, REVISION, IDENTITY)

    def restore(self, **kwargs):
        inputs.restore(self.consumer, self.artifact,
                       kwargs.get("revision", REVISION), kwargs.get("identity", IDENTITY))

    def change_manifest(self, change):
        path = self.artifact / inputs.MANIFEST
        manifest = json.loads(path.read_text(encoding="utf-8"))
        change(manifest)
        path.write_text(json.dumps(manifest), encoding="utf-8")

    def test_round_trip_relocates_only_inventoried_outputs_and_verifies(self):
        self.pack()
        for path in inputs.inventory(self.consumer)["files"].values():
            path.unlink()
        self.restore()
        inputs.verify(self.consumer)
        self.assertEqual(len(list((self.artifact / "files").iterdir())), 4)
        self.assertFalse((self.artifact / "cl.exe").exists())

    def test_only_immutable_build_outputs_use_local_hard_links(self):
        with patch.object(inputs.os, "link", wraps=inputs.os.link) as link:
            self.pack()
            self.restore()
        inputs.verify(self.consumer)
        producer = inputs.inventory(self.producer)["files"]
        consumer = inputs.inventory(self.consumer)["files"]
        staged = [path for key, path in sorted(producer.items()) if "|@BUILD@/" in key]
        self.assertTrue(staged)
        self.assertEqual([call.args[0] for call in link.call_args_list[:len(staged)]], staged)
        self.assertEqual(link.call_count, 2 * len(staged))
        for index, (key, path) in enumerate(sorted(producer.items())):
            if "|@PACKAGES@/" in key:
                blob = inputs.payload(self.artifact, index)
                self.assertFalse(blob.samefile(path))
                self.assertFalse(blob.samefile(consumer[key]))

    def test_copy_fallback_preserves_inputs_across_volumes(self):
        with patch.object(inputs.os, "link", side_effect=OSError("different volume")):
            self.pack()
            self.restore()
        inputs.verify(self.consumer)
        consumer = inputs.inventory(self.consumer)["files"]
        for index, (key, path) in enumerate(sorted(inputs.inventory(self.producer)["files"].items())):
            blob = inputs.payload(self.artifact, index)
            self.assertFalse(blob.samefile(path))
            self.assertFalse(blob.samefile(consumer[key]))

    def test_restore_requires_matching_revision_and_producer_attempt(self):
        self.pack()
        for args in ({"identity": "12345-3"}, {"revision": "b" * 40}):
            with self.subTest(args=args), self.assertRaises(ValueError):
                self.restore(**args)

    def test_compiler_binary_and_actual_version_must_match(self):
        self.pack()
        compiler = self.consumer.parents[1] / "cl.exe"
        compiler.write_bytes(b"different compiler")
        with self.assertRaisesRegex(ValueError, "compiler_sha256"):
            self.restore()
        compiler.write_bytes(b"the same actual compiler binary")
        manifest = self.consumer / inputs.INVENTORY
        manifest.write_text(manifest.read_text().replace("19.44.35222.0", "19.45.1.0"))
        with self.assertRaisesRegex(ValueError, "settings"):
            self.restore()

    def test_changed_compile_flags_fail_closed(self):
        self.pack()
        path = self.consumer / inputs.INVENTORY
        path.write_text(path.read_text().replace("/Ob1", "/Ob2"))
        with self.assertRaisesRegex(ValueError, "settings"):
            self.restore()

    def test_missing_or_corrupt_payload_is_rejected_before_outputs_change(self):
        self.pack()
        path = inputs.payload(self.artifact, 0)
        original = path.read_bytes()
        destination = next(iter(inputs.inventory(self.consumer)["files"].values()))
        destination.write_bytes(b"untouched consumer marker")
        for contents in (b"corrupt", None):
            with self.subTest(contents=contents):
                if contents is None:
                    path.unlink()
                else:
                    path.write_bytes(contents)
                with self.assertRaises((ValueError, OSError)):
                    self.restore()
                self.assertEqual(destination.read_bytes(), b"untouched consumer marker")
                path.write_bytes(original)

    def test_manifest_cannot_add_or_omit_files_or_supply_paths(self):
        self.pack()
        path = self.artifact / inputs.MANIFEST
        original = path.read_text()
        for change in (lambda value: value["files"].pop(next(iter(value["files"]))),
                       lambda value: value["files"].update({
                           "../../outside": {"size": 1, "sha256": "a" * 64}}),
                       lambda value: value.update({"command": "do not run this"})):
            with self.subTest(change=change), self.assertRaises(ValueError):
                self.change_manifest(change)
                self.restore()
            path.write_text(original)

    def test_verification_rejects_missing_receipt_and_modified_link_input(self):
        with self.assertRaises(OSError):
            inputs.verify(self.consumer)
        self.pack()
        self.restore()
        destination = next(iter(inputs.inventory(self.consumer)["files"].values()))
        destination.write_bytes(b"mixed inputs")
        with self.assertRaisesRegex(ValueError, "corrupt/mixed"):
            inputs.verify(self.consumer)

    def test_external_package_is_verified_and_never_overwritten(self):
        self.pack()
        source_manifest = self.consumer / inputs.INVENTORY
        package = self.root / "shared-packages"
        external = package / "x64-windows-static-md/lib/zstd.lib"
        external.parent.mkdir(parents=True)
        external.write_bytes(b"different shared dependency")
        source_manifest.write_text(source_manifest.read_text().replace(
            (self.consumer / "vcpkg_installed").as_posix(), package.as_posix()))
        with self.assertRaisesRegex(ValueError, "corrupt/mixed"):
            self.restore()
        self.assertEqual(external.read_bytes(), b"different shared dependency")

    def test_payload_symlink_is_rejected(self):
        self.pack()
        path = inputs.payload(self.artifact, 0)
        original = path.read_bytes()
        path.unlink()
        outside = self.root / "outside.bin"
        outside.write_bytes(original)
        try:
            path.symlink_to(outside)
        except OSError:
            path.write_bytes(original)
            original_lstat = Path.lstat

            def reparse_lstat(candidate, *args, **kwargs):
                info = original_lstat(candidate, *args, **kwargs)
                if candidate == self.artifact / "files":
                    return SimpleNamespace(st_mode=info.st_mode, st_file_attributes=0x400)
                return info

            link_context = patch.object(Path, "lstat", reparse_lstat)
        else:
            link_context = contextlib.nullcontext()
        with link_context, self.assertRaisesRegex(ValueError, "links/reparse"):
            self.restore()

    def test_duplicate_manifest_keys_are_rejected(self):
        self.pack()
        path = self.artifact / inputs.MANIFEST
        path.write_text('{"schema": 1, "schema": 1}')
        with self.assertRaisesRegex(ValueError, "duplicate JSON"):
            self.restore()


if __name__ == "__main__":
    unittest.main()
