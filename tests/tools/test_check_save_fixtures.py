import importlib.util
from pathlib import Path
import subprocess
import tempfile
import unittest


SCRIPT = Path(__file__).resolve().parents[2] / "tools" / "check_save_fixtures.py"
spec = importlib.util.spec_from_file_location("check_save_fixtures", SCRIPT)
guard = importlib.util.module_from_spec(spec)
spec.loader.exec_module(guard)


class CheckSaveFixturesTest(unittest.TestCase):
    def setUp(self):
        scratch = tempfile.TemporaryDirectory()
        self.addCleanup(scratch.cleanup)
        self.root = Path(scratch.name)
        self.git("init", "-q")
        self.write(guard.WORLD_HEADER, "static constexpr std::uint32_t kStateSchema = 15;\n")
        self.write(f"{guard.FIXTURES_DIR}/15/existing.psv", "original fixture")
        self.base = self.commit()

    def git(self, *args):
        return subprocess.check_output(["git", *args], cwd=self.root, text=True).strip()

    def write(self, name, content):
        path = self.root / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(content, encoding="utf-8")

    def commit(self):
        self.git("add", ".")
        self.git("-c", "user.name=Save fixture test", "-c", "user.email=test@example.com",
                 "-c", "commit.gpgsign=false", "commit", "-qm", "test fixtures")
        return self.git("rev-parse", "HEAD")

    def bump_schema(self, schema=16):
        self.write(guard.WORLD_HEADER, f"static constexpr std::uint32_t kStateSchema = {schema};\n")

    def test_unchanged_schema_does_not_require_a_new_fixture(self):
        self.write("README.md", "another change")
        self.assertEqual(guard.check(self.root, self.base, self.commit()), [])

    def test_bump_requires_a_new_fixture_for_the_predecessor_schema(self):
        self.bump_schema()
        self.write(f"{guard.FIXTURES_DIR}/15/existing.psv", "edited existing fixture")
        self.write(f"{guard.FIXTURES_DIR}/15/README.md", "this is not a fixture")
        self.write(f"{guard.FIXTURES_DIR}/16/new.psv", "wrong schema")
        self.assertEqual(guard.check(self.root, self.base, self.commit()), [15])

        self.write(f"{guard.FIXTURES_DIR}/15/new.psv", "new predecessor fixture")
        self.assertEqual(guard.check(self.root, self.base, self.commit()), [])

    def test_renaming_an_existing_fixture_does_not_satisfy_the_guard(self):
        self.bump_schema()
        self.git("mv", f"{guard.FIXTURES_DIR}/15/existing.psv", f"{guard.FIXTURES_DIR}/15/renamed.psv")
        self.assertEqual(guard.check(self.root, self.base, self.commit()), [15])

    def test_multiple_schema_steps_each_require_a_fixture(self):
        self.bump_schema(17)
        self.write(f"{guard.FIXTURES_DIR}/16/new.psv", "intermediate fixture")
        self.assertEqual(guard.check(self.root, self.base, self.commit()), [15])


if __name__ == "__main__":
    unittest.main()
