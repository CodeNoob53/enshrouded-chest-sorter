"""python -m unittest discover tests"""

import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import release  # noqa: E402

LOG = """# Changelog

## [Unreleased]

### Fixed

- A thing.

## [0.2.0] - 2026-12-26

- Old.

[Unreleased]: https://example.com/r/compare/v0.2.0...HEAD
[0.2.0]: https://example.com/r/compare/v0.1.0...v0.2.0
"""


def pr(**changes):
    base = {"number": 1, "body": "Вага зміни: низька", "labels": [], "by_owner": True,
            "commits": ["fix: a"], "files": ["src/a.cpp", "CHANGELOG.md"]}
    return base | changes


class Weight(unittest.TestCase):
    def test_words(self):
        for text, level in {
            "Вага зміни: середня": "medium", "**Вага зміни:** висока": "high", "вага зміни : Без ваги.": "none",
            "a\r\n- Change weight: `low`\r\nb": "low", "Вага зміни: major": "high",
            "Вага зміни:": None, "Вага зміни: низька, середня": None, "": None, None: None,
            "<!-- Вага зміни: висока -->\nВага зміни: низька": "low", "Вага зміни:\nвисока": None,
        }.items():
            self.assertEqual(release.level_from_text(text), level, text)

    def test_label_wins(self):
        self.assertEqual(release.decide_level(pr(labels=["size:S", "version:high"])), "high")
        for labels in (["version:low", "version:high"], ["version:odd"]):
            with self.assertRaises(release.Problem):
                release.decide_level(pr(labels=labels))

    def test_strangers_only_propose(self):
        with self.assertRaisesRegex(release.Problem, "пропонує: low"):
            release.decide_level(pr(by_owner=False))
        self.assertEqual(release.decide_level(pr(by_owner=False, labels=["version:medium"])), "medium")

    def test_commits(self):
        for messages, level in ((["docs: a", "ci: b"], "none"), (["fix: a", "feat (mod): b"], "medium"),
                                (["feat!: a"], "high"), (["feat(x)!: a"], "high"), (["fix: a\n\nBREAKING CHANGE: b"], "high"),
                                (["Merge branch 'feat: x'"], "none"), ([], "none")):
            self.assertEqual(release.level_from_commits(messages), level, messages)


class Check(unittest.TestCase):
    def test_good(self):
        self.assertEqual(release.check(pr(), LOG), ("low", []))
        self.assertEqual(release.check(pr(body="Вага зміни: без ваги", commits=["docs: a"], files=["README.md"]), LOG), ("none", []))
        ci = pr(body="Вага зміни: без ваги", commits=["fix: a workflow"], files=[".github/workflows/ci.yml"])
        self.assertEqual(release.check(ci, LOG), ("none", []))

    def test_too_light(self):
        with self.assertRaisesRegex(release.Problem, "замала"):
            release.check(pr(commits=["feat: a"]), LOG)
        level, warnings = release.check(pr(commits=["feat: a"], labels=["version:low"]), LOG)
        self.assertEqual((level, len(warnings)), ("low", 1))

    def test_shipped_files_need_weight(self):
        with self.assertRaisesRegex(release.Problem, "гравці"):
            release.check(pr(body="Вага зміни: без ваги", commits=["refactor: a"]), LOG)

    def test_changelog(self):
        with self.assertRaisesRegex(release.Problem, "CHANGELOG"):
            release.check(pr(files=["src/a.cpp"]), LOG)
        with self.assertRaisesRegex(release.Problem, "CHANGELOG"):
            release.check(pr(), LOG.replace("### Fixed\n\n- A thing.\n", ""))


class Version(unittest.TestCase):
    def test_next(self):
        for current, level, wanted in (("0.2.0", "low", "0.2.1"), ("0.2.1", "medium", "0.3.0"), ("0.3.1", "high", "0.4.0"),
                                       ("1.4.2", "low", "1.4.3"), ("1.4.2", "medium", "1.5.0"), ("1.4.2", "high", "2.0.0"),
                                       ("0.9.9", "low", "0.9.10")):
            self.assertEqual(release.next_version(current, level), wanted)
        with self.assertRaises(release.Problem):
            release.next_version("0.2.0", "none")

    def test_stamp(self):
        text = release.stamp(LOG, "0.2.1", "0.2.0", "2027-01-02")
        self.assertIn("## [Unreleased]\n\n## [0.2.1] - 2027-01-02\n\n### Fixed\n\n- A thing.\n", text)
        self.assertIn("[Unreleased]: https://example.com/r/compare/v0.2.1...HEAD\n"
                      "[0.2.1]: https://example.com/r/compare/v0.2.0...v0.2.1\n[0.2.0]:", text)
        self.assertEqual(release.notes(text, "0.2.1"), "### Fixed\n\n- A thing.\n")
        self.assertEqual(release.unreleased(text), "")
        for version in ("0.2.0", "0.2.2"):
            with self.assertRaises(release.Problem):
                release.stamp(LOG if version == "0.2.0" else text, version, "0.2.0", "2027-01-02")

    def test_shipped_changelog_can_be_stamped(self):
        text = (ROOT / "CHANGELOG.md").read_text(encoding="utf-8")
        text = text.replace("## [Unreleased]\n", "## [Unreleased]\n\n- Something.\n", 1)
        self.assertIn("[99.0.0]: https://github.com/", release.stamp(text, "99.0.0", "0.2.0", "2027-01-02"))


class Prepare(unittest.TestCase):
    """The whole step in a throwaway repository, without GitHub."""

    def setUp(self):
        folder = tempfile.TemporaryDirectory(ignore_cleanup_errors=True)
        self.addCleanup(folder.cleanup)
        self.addCleanup(os.chdir, os.getcwd())
        os.chdir(folder.name)
        for command in (["init", "-q", "-b", "main"], ["config", "user.name", "t"], ["config", "user.email", "t@example.invalid"],
                        ["config", "core.autocrlf", "false"]):
            self.git(*command)
        Path("CHANGELOG.md").write_text(LOG, encoding="utf-8", newline="\n")
        self.git("add", ".")
        self.git("commit", "-qm", "first")
        self.git("tag", "-a", "v0.2.0", "-m", "v0.2.0")
        self.git("commit", "-q", "--allow-empty", "-m", "fix: merged")

    def git(self, *command):
        return subprocess.run(["git", *command], check=True, capture_output=True, text=True).stdout.strip()

    def prepare(self, level="low", wanted="", released=True):
        out = Path("output.txt")
        out.write_text("")
        with mock.patch.object(release, "has_release", return_value=released), \
                mock.patch.object(release, "merged_level", return_value=level), \
                mock.patch.dict(os.environ, GITHUB_OUTPUT=str(out)):
            release.prepare("o/r", wanted)
        return dict(line.split("=", 1) for line in out.read_text().splitlines())

    def test_release(self):
        self.assertEqual(self.prepare(), {"version": "0.2.1", "push": "true", "prerelease": "true"})
        self.assertEqual(self.git("describe", "--tags", "--exact-match"), "v0.2.1")
        self.assertEqual(self.git("log", "-1", "--format=%s"), "chore: release 0.2.1")
        self.assertIn("A thing", Path("notes.md").read_text())

    def test_nothing_to_release(self):
        head = self.git("rev-parse", "HEAD")
        self.assertEqual(self.prepare(level="none"), {"version": ""})
        self.assertEqual((self.git("rev-parse", "HEAD"), self.git("tag")), (head, "v0.2.0"))

    def test_first_stable_is_asked_for(self):
        self.assertEqual(self.prepare(wanted="1.0.0"), {"version": "1.0.0", "push": "true", "prerelease": "false"})
        with self.assertRaises(release.Problem):
            self.prepare(wanted="0.9.0")

    def test_unfinished_release_is_finished(self):
        self.assertEqual(self.prepare(released=False), {"version": "0.2.0", "push": "false", "prerelease": "true"})
        self.assertEqual(self.git("describe", "--tags", "--exact-match"), "v0.2.0")


if __name__ == "__main__":
    unittest.main()
