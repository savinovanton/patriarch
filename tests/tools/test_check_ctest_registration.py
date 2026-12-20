import importlib.util
import json
from pathlib import Path
import unittest


SCRIPT = Path(__file__).resolve().parents[2] / "tools" / "check_ctest_registration.py"
spec = importlib.util.spec_from_file_location("check_ctest_registration", SCRIPT)
guard = importlib.util.module_from_spec(spec)
spec.loader.exec_module(guard)


class CTestRegistrationTest(unittest.TestCase):
    exe = Path("build", "tests", "patriarch_tests").resolve()

    def test_ctest_can_report_more_entries_while_skipping_a_case(self):
        expected = guard.expected_cases(
            b'<doctest><TestCase name="first; second"/><TestCase name="control"/></doctest>'
        )
        actual = self.registrations(("first", "first"), (" second", " second"), ("control", "control"))
        self.assertEqual(list((expected - actual).elements()), [("first; second", ("--test-case=first; second",))])
        self.assertEqual(sum((actual - expected).values()), 2)

    def test_exact_filters_multiplicity_and_unrelated_entries(self):
        expected = guard.expected_cases(
            b'<doctest><TestCase name="x, y"/><TestCase name="x, y"/>'
            b'<TestCase name="skip" skipped="true"/></doctest>'
        )
        appropriate = [("x, y", r"x\, y"), ("x, y", r"x\, y")]
        self.assertEqual(self.registrations(*appropriate), expected)
        self.assertNotEqual(self.registrations(*appropriate[:1]), expected)
        self.assertNotEqual(self.registrations(("x, y", "x, y"), ("x, y", "x, y")), expected)

    def test_cross_executable_collision_is_rejected_in_either_order(self):
        own = {"name": "same case", "command": [str(self.exe), "--test-case=same case"]}
        other_exe = self.exe.with_name("other")
        other = {"name": "same case", "command": [str(other_exe), "--test-case=wrong filter"]}
        for entries in ((own, other), (other, own)):
            with self.subTest(entries=entries):
                with self.assertRaisesRegex(ValueError, "same case.*discovered by both") as error:
                    self.listed_cases(entries)
                self.assertIn(str(other_exe), str(error.exception))

    def test_cross_executable_collision_requires_a_shared_discovered_name(self):
        other_exe = str(self.exe.with_name("other"))
        third_exe = str(self.exe.with_name("third"))
        entries = [
            {"name": "same case", "command": [str(self.exe), "--test-case=same case"]},
            {"name": "same case", "command": [other_exe]},
            {"name": "same case", "command": [other_exe, "--test-case=same case"],
             "properties": [{"name": "DISABLED", "value": True}]},
            {"name": "same case"},
            {"name": "same case extended", "command": [other_exe, "--test-case=same case"]},
            {"name": "other case", "command": [other_exe, "--test-case=other case"]},
            {"name": "other case", "command": [third_exe, "--test-case=other case"]},
        ]
        self.assertEqual(self.listed_cases(entries), {("same case", ("--test-case=same case",)): 1})

    def test_empty_listing_cannot_pass(self):
        with self.assertRaises(ValueError):
            guard.expected_cases(b"<doctest/>")

    def registrations(self, *pairs):
        entries = [
            {"name": name, "command": [str(self.exe), "--test-case=" + pattern]}
            for name, pattern in pairs
        ]
        entries.extend((
            {"name": "manual aggregate", "command": [str(self.exe)]},
            {"name": "other binary", "command": [str(self.exe.with_name("other")), "--test-case=x"]},
            {"name": "disabled", "command": [str(self.exe), "--test-case=skip"],
             "properties": [{"name": "DISABLED", "value": True}]},
        ))
        return self.listed_cases(entries)

    def listed_cases(self, entries):
        return guard.registered_cases(json.dumps({"tests": entries}).encode(), self.exe)


if __name__ == "__main__":
    unittest.main()
