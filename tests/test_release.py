"""python -m unittest discover tests"""

import os
import shutil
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
    base = {"number": 1, "body": "Вага зміни: низька\nТип релізу: release", "labels": [], "by_owner": True,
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
        self.assertEqual(release.check(pr(body="Вага зміни: без ваги\nТип релізу: none", commits=["docs: a"], files=["README.md"]), LOG), ("none", []))
        ci = pr(body="Вага зміни: без ваги\nТип релізу: none", commits=["fix: a workflow"], files=[".github/workflows/ci.yml"])
        self.assertEqual(release.check(ci, LOG), ("none", []))

    def test_too_light(self):
        with self.assertRaisesRegex(release.Problem, "замала"):
            release.check(pr(commits=["feat: a"]), LOG)
        level, warnings = release.check(pr(commits=["feat: a"], labels=["version:low"]), LOG)
        self.assertEqual((level, len(warnings)), ("low", 1))

    def test_shipped_files_need_weight(self):
        with self.assertRaisesRegex(release.Problem, "гравці"):
            release.check(pr(body="Вага зміни: без ваги\nТип релізу: none", commits=["refactor: a"]), LOG)

    def test_changelog(self):
        with self.assertRaisesRegex(release.Problem, "CHANGELOG"):
            release.check(pr(files=["src/a.cpp"]), LOG)
        with self.assertRaisesRegex(release.Problem, "CHANGELOG"):
            release.check(pr(), LOG.replace("### Fixed\n\n- A thing.\n", ""))


class Stage(unittest.TestCase):
    def test_selection(self):
        for body, stage in [("Тип релізу: dev", "dev"), ("**Release type:** RC\r\n", "rc"),
                            ("<!-- Release type: none -->\nТип релізу: prerelease", "beta")]:
            self.assertEqual(release.decide_stage(pr(body=body), "low"), stage)
        self.assertEqual(release.decide_stage(pr(by_owner=False, labels=["release:alpha"]), "low"), "alpha")
        for change in [pr(labels=["release:a"]), pr(labels=["release:dev", "release:beta"]),
                       pr(by_owner=False), pr(body=""), pr(body="Release type: unknown"),
                       pr(body="Release type: none"), pr(body="Release type: rc\nТип релізу: dev"),
                       pr(files=["README.md", "CHANGELOG.md"])]:
            with self.assertRaises(release.Problem):
                release.decide_stage(change, "low")
        with self.assertRaises(release.Problem):
            release.decide_stage(pr(), "none")

    def test_pending_work(self):
        changes = {1: pr(body="Change weight: medium\nRelease type: dev"),
                   2: pr(body="Change weight: low\nRelease type: alpha"),
                   3: pr(body="Change weight: none\nRelease type: none", files=["docs/a.md"])}
        def pulls(path):
            return [{"number": int(path.split("/")[-2]), "merged_at": "today", "base": {"ref": "main"}}]
        with mock.patch.object(release, "run", side_effect=["3 2 1", "2 1", "3", ""]), \
                mock.patch.object(release, "api", side_effect=pulls), \
                mock.patch.object(release, "load_pr", side_effect=lambda repo, n: changes[n]):
            self.assertEqual(release.merged_plan("o/r", "0.6.1"), ("medium", "none"))
            self.assertEqual(release.merged_plan("o/r", "0.6.1"), ("medium", "alpha"))
            self.assertEqual(release.merged_plan("o/r", "0.6.1"), ("none", "none"))
            self.assertEqual(release.merged_plan("o/r", "0.6.1"), ("none", "none"))

    def test_transitions(self):
        self.assertEqual(release.plan("0.6.1", "medium", "alpha"), "0.7.0-alpha.1")
        self.assertEqual(release.plan("0.7.0-alpha.1", "low", "alpha"), "0.7.0-alpha.2")
        self.assertEqual(release.plan("0.7.0-alpha.2", "high", "rc"), "0.7.0-rc.1")
        self.assertEqual(release.plan("0.7.0-rc.1", "none", "release"), "0.7.0")
        self.assertEqual(release.plan("0.7.0-rc.1", "none", "beta", "1.0.0"), "1.0.0-beta.1")
        for args in [("0.7.0-rc.1", "low", "beta"), ("0.7.0", "low", "alpha", "0.7.0"),
                     ("0.7.0", "low", "unknown"), ("0.7.0", "low", "release", "0.8.0-rc.1")]:
            with self.assertRaises(release.Problem):
                release.plan(*args)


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

    def prepare(self, level="low", wanted="", released=True, stage="release", override="auto"):
        out = Path("output.txt")
        out.write_text("")
        with mock.patch.object(release, "has_release", return_value=released), \
                mock.patch.object(release, "merged_plan", return_value=(level, stage)), \
                mock.patch.dict(os.environ, GITHUB_OUTPUT=str(out)):
            release.prepare("o/r", wanted, override)
        return dict(line.split("=", 1) for line in out.read_text().splitlines())

    @unittest.skipUnless(shutil.which("cmake"), "requires CMake")
    def test_binary_version(self):
        prefix = (ROOT / "CMakeLists.txt").read_text(encoding="utf-8").split("project(")[0]
        prefix += 'file(WRITE "diagnostics.txt" "${MOD_DEV_BUILD}")\n'
        Path("version.cmake").write_text(prefix, encoding="utf-8")
        def version(*args, diagnostics=True):
            result = subprocess.run(["cmake", *args, "-P", "version.cmake"], check=True,
                                    capture_output=True, text=True).stdout.strip()
            self.assertEqual(Path("diagnostics.txt").read_text(), "1" if diagnostics else "0")
            return result
        self.assertRegex(version(), r"Version 0\.2\.1-dev\.1\+[0-9a-f]+$")
        self.assertIn("Version 0.3.0-dev.2+abc", version("-DDEV_BUILD=0.3.0-dev.2+abc"))
        self.prepare(level="medium", stage="beta")
        self.assertEqual(version(diagnostics=False), "-- Version 0.3.0-beta.1")
        self.git("commit", "-q", "--allow-empty", "-m", "fix: another")
        self.assertRegex(version(), r"Version 0\.3\.0-dev\.1\+[0-9a-f]+$")
        self.prepare(stage="release")
        self.assertEqual(version(diagnostics=False), "-- Version 0.3.0")

    def test_cycle(self):
        dev = self.prepare(level="medium", stage="dev")
        self.assertRegex(dev["dev"], r"^0\.3\.0-dev\.1\+[0-9a-f]+$")
        self.assertEqual(dev["version"], "")
        self.assertEqual(self.git("tag"), "v0.2.0")
        first = self.prepare(level="medium", stage="dev", override="alpha")
        self.assertEqual(first, {"version": "0.3.0-alpha.1", "push": "true", "prerelease": "true"})
        self.assertEqual(Path("CHANGELOG.md").read_text(), LOG)
        self.assertEqual(self.prepare(level="none", stage="none"), {"version": ""})
        self.assertEqual(self.prepare(level="none", override="alpha"), {"version": ""})
        self.assertEqual(self.prepare(released=False), first | {"push": "false"})
        self.git("switch", "-q", "main")
        self.git("commit", "-q", "--allow-empty", "-m", "fix: another")
        self.assertEqual(self.prepare(stage="alpha")["version"], "0.3.0-alpha.2")
        self.assertEqual(self.prepare(level="none", override="rc")["version"], "0.3.0-rc.1")
        final = self.prepare(level="none", override="release")
        self.assertEqual(final, {"version": "0.3.0", "push": "true", "prerelease": "false"})
        self.assertIn("v0.2.0...v0.3.0", Path("CHANGELOG.md").read_text())
        self.assertIn("A thing", Path("notes.md").read_text())
        self.assertEqual(self.prepare(level="none", stage="none"), {"version": ""})

    def test_release(self):
        self.assertEqual(self.prepare(), {"version": "0.2.1", "push": "true", "prerelease": "false"})
        self.assertEqual(self.git("describe", "--tags", "--exact-match"), "v0.2.1")
        self.assertEqual(self.git("log", "-1", "--format=%s"), "chore: release 0.2.1")
        self.assertIn("A thing", Path("notes.md").read_text())

    def test_manual_and_docs(self):
        self.assertEqual(self.prepare(level="medium", stage="none"), {"version": ""})
        self.assertEqual(self.prepare(override="none"), {"version": ""})
        dev = self.prepare(level="none", stage="none", override="dev")
        self.assertEqual(dev, self.prepare(level="none", stage="none", override="dev"))
        self.assertTrue(dev["dev"].startswith("0.2.1-dev."))
        with self.assertRaises(release.Problem):
            self.prepare(released=False, override="dev")
        self.assertEqual(self.git("tag"), "v0.2.0")
        self.assertEqual(self.prepare(wanted="1.0.0", override="rc")["version"], "1.0.0-rc.1")
        self.assertEqual(self.prepare(level="none", wanted="1.0.0", override="rc"), {"version": ""})
        self.assertEqual(self.prepare(level="none", override="release")["version"], "1.0.0")

    def test_nothing_to_release(self):
        head = self.git("rev-parse", "HEAD")
        self.assertEqual(self.prepare(level="none"), {"version": ""})
        self.assertEqual((self.git("rev-parse", "HEAD"), self.git("tag")), (head, "v0.2.0"))

    def test_first_stable_is_asked_for(self):
        self.assertEqual(self.prepare(wanted="1.0.0"), {"version": "1.0.0", "push": "true", "prerelease": "false"})
        with self.assertRaises(release.Problem):
            self.prepare(wanted="0.9.0")

    def test_unfinished_release_is_finished(self):
        self.assertEqual(self.prepare(released=False), {"version": "0.2.0", "push": "false", "prerelease": "false"})
        self.assertEqual(self.git("describe", "--tags", "--exact-match"), "v0.2.0")


if __name__ == "__main__":
    unittest.main()
