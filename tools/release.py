"""Versions and the change history, used by the workflows in .github/workflows.

    python tools/release.py check    is this pull request ready to be merged
    python tools/release.py prepare  write the next version into CHANGELOG.md,
                                     commit it and tag it (nothing is pushed)

The version lives only in the git tags. How it grows is decided by the weight
of the merged pull requests, see docs/RELEASING.md.
"""

import datetime
import json
import os
import re
import subprocess
import sys
from pathlib import Path

LEVELS = ["none", "low", "medium", "high"]
WORDS = {
    "none": ["без ваги", "none"],
    "low": ["низька", "low", "patch"],
    "medium": ["середня", "medium", "minor"],
    "high": ["висока", "high", "major"],
}
LABEL = "version:"
CHANGELOG = Path("CHANGELOG.md")
# Changes here reach the players, so they need a release.
SHIPPED = ("src/", "config/")


class Problem(Exception):
    pass


def level_from_text(body):
    """The line "Вага зміни: середня" or "Change weight: medium"."""
    body = re.sub(r"<!--.*?-->", "", body or "", flags=re.S)
    line = re.search(r"^[ \t>*_#-]*(?:вага зміни|change weight)[ \t*_]*:[ \t*_`]*([^\r\n`*_]*)", body, re.I | re.M)
    if not line:
        return None
    text = line[1].strip().rstrip(".").lower()
    return next((level for level, words in WORDS.items() if text in words), None)


def level_from_labels(labels):
    found = [name[len(LABEL):] for name in labels if name.startswith(LABEL)]
    if len(found) > 1:
        raise Problem("Кілька міток version:*, потрібна одна. / Only one version:* label is allowed.")
    if found and found[0] not in LEVELS:
        raise Problem(f"Невідома мітка {LABEL}{found[0]}.")
    return found[0] if found else None


def decide_level(pr):
    """The label of the owner wins. Strangers can only propose."""
    label = level_from_labels(pr["labels"])
    if label:
        return label
    proposed = level_from_text(pr["body"])
    if not pr["by_owner"]:
        hint = f"Автор пропонує: {proposed}. " if proposed else ""
        raise Problem(f"{hint}Власник репозиторію має поставити мітку {LABEL}none, low, medium або high. / "
                      "Waiting for a version:* label from the owner.")
    if not proposed:
        raise Problem("В описі PR потрібен рядок «Вага зміни:» з одним словом: низька, середня, висока або без ваги.")
    return proposed


def level_from_commits(messages):
    """What the commit messages say at least."""
    level = "none"
    for message in messages:
        head = re.match(r"(\w+)\s*(?:\([^)]*\))?(!)?:", message)
        found = "none"
        if (head and head[2]) or re.search(r"^BREAKING[ -]CHANGE:", message, re.M):
            found = "high"
        elif head and head[1] == "feat":
            found = "medium"
        elif head and head[1] == "fix":
            found = "low"
        level = max(level, found, key=LEVELS.index)
    return level


def unreleased(text):
    part = re.search(r"^## \[Unreleased\][^\n]*\n(.*?)(?=^## \[|^\[[^\]]+\]:|\Z)", text, re.S | re.M)
    if not part:
        raise Problem("У CHANGELOG.md немає розділу [Unreleased].")
    return part[1].strip()


def check(pr, changelog):
    level = decide_level(pr)
    by_label = level_from_labels(pr["labels"]) is not None
    warnings = []
    shipped = [name for name in pr["files"] if name.startswith(SHIPPED)]
    needed = level_from_commits(pr["commits"]) if shipped else "none"
    if LEVELS.index(level) < LEVELS.index(needed):
        text = f"Вага «{level}» замала: коміти кажуть щонайменше «{needed}»."
        if not by_label:
            raise Problem(text)
        warnings.append(text)
    elif level == "none" and shipped:
        text = f"Без ваги, але змінено те, що отримують гравці: {shipped[0]}."
        if not by_label:
            raise Problem(text)
        warnings.append(text)
    if level != "none" and (str(CHANGELOG) not in pr["files"] or not unreleased(changelog)):
        raise Problem("Потрібен запис у CHANGELOG.md, у розділі [Unreleased]. / Add an entry under [Unreleased] in CHANGELOG.md.")
    return level, warnings


def parse_version(text):
    match = re.fullmatch(r"v?(\d+)\.(\d+)\.(\d+)", text)
    if not match:
        raise Problem(f"{text} не є версією X.Y.Z.")
    return tuple(map(int, match.groups()))


def next_version(current, level):
    major, minor, patch = parse_version(current)
    if level == "high" and major > 0:
        return f"{major + 1}.0.0"
    # Until 1.0 anything may change, so a high weight raises the middle number.
    if level in ("high", "medium"):
        return f"{major}.{minor + 1}.0"
    if level == "low":
        return f"{major}.{minor}.{patch + 1}"
    raise Problem("Без ваги версія не змінюється.")


def stamp(text, version, previous, date):
    """Turns [Unreleased] into the section of the new version."""
    if not unreleased(text):
        raise Problem("Розділ [Unreleased] порожній, нічого випускати.")
    if f"## [{version}]" in text:
        raise Problem(f"У CHANGELOG.md вже є версія {version}.")
    text = re.sub(r"^## \[Unreleased\][^\n]*\n", f"## [Unreleased]\n\n## [{version}] - {date}\n", text, count=1, flags=re.M)
    link = re.compile(r"^\[Unreleased\]: (\S+)/compare/\S+\.\.\.HEAD$", re.M)
    if not link.search(text):
        raise Problem("У CHANGELOG.md немає посилання [Unreleased].")
    return link.sub(
        lambda m: f"[Unreleased]: {m[1]}/compare/v{version}...HEAD\n"
        f"[{version}]: {m[1]}/compare/v{previous}...v{version}", text, count=1)


def notes(text, version):
    part = re.search(rf"^## \[{re.escape(version)}\][^\n]*\n(.*?)(?=^## \[|^\[[^\]]+\]:|\Z)", text, re.S | re.M)
    if not part or not part[1].strip():
        raise Problem(f"У CHANGELOG.md немає опису версії {version}.")
    return part[1].strip() + "\n"


def run(*command):
    return subprocess.run(command, check=True, capture_output=True, text=True, encoding="utf-8").stdout.strip()


def api(path):
    pages = json.loads(run("gh", "api", "--paginate", "--slurp", path))
    return [item for page in pages for item in page] if isinstance(pages[0], list) else pages[0]


def load_pr(repo, number):
    pr = api(f"repos/{repo}/pulls/{number}")
    return {
        "number": number,
        "body": pr["body"],
        "labels": [label["name"] for label in pr["labels"]],
        "by_owner": pr["user"]["login"] == repo.split("/")[0],
        "commits": [c["commit"]["message"] for c in api(f"repos/{repo}/pulls/{number}/commits")],
        "files": [f["filename"] for f in api(f"repos/{repo}/pulls/{number}/files")],
    }


def merged_level(repo, previous):
    """The highest weight among the pull requests merged after the last tag."""
    level, seen = "none", set()
    for commit in run("git", "rev-list", "--first-parent", f"v{previous}..HEAD").split():
        numbers = [pr["number"] for pr in api(f"repos/{repo}/commits/{commit}/pulls") if pr["merged_at"]]
        if not numbers:
            print(f"::warning::{commit[:7]} is not from a pull request, it does not count")
        for number in set(numbers) - seen:
            seen.add(number)
            found = decide_level(load_pr(repo, number))
            print(f"#{number}: {found}")
            level = max(level, found, key=LEVELS.index)
    return level


def write_output(**values):
    with open(os.environ.get("GITHUB_OUTPUT", os.devnull), "a", encoding="utf-8") as file:
        for name, value in values.items():
            print(f"{name}={value}")
            file.write(f"{name}={value}\n")


def has_release(repo, tag):
    done = subprocess.run(["gh", "api", f"repos/{repo}/releases/tags/{tag}"], capture_output=True, text=True)
    if done.returncode and "HTTP 404" not in done.stderr:
        raise Problem(f"GitHub не відповів про реліз {tag}: {done.stderr.strip()}")
    return done.returncode == 0


def prepare(repo, wanted):
    previous = run("git", "describe", "--tags", "--abbrev=0", "--match", "v[0-9]*")[1:]
    if not has_release(repo, f"v{previous}"):
        # The last run stopped between the tag and the release: finish it.
        run("git", "checkout", "--quiet", f"v{previous}")
        version, push = previous, "false"
    else:
        if wanted:
            version = "{}.{}.{}".format(*parse_version(wanted))
            if parse_version(version) <= parse_version(previous):
                raise Problem(f"{version} не новіша за {previous}.")
        else:
            level = merged_level(repo, previous)
            if level == "none":
                write_output(version="")
                return
            version = next_version(previous, level)
        date = datetime.datetime.now(datetime.timezone.utc).date().isoformat()
        text = stamp(CHANGELOG.read_text(encoding="utf-8"), version, previous, date)
        CHANGELOG.write_text(text, encoding="utf-8", newline="\n")
        run("git", "commit", "--quiet", "-m", f"chore: release {version}", str(CHANGELOG))
        run("git", "tag", "-a", f"v{version}", "-m", f"v{version}")
        push = "true"
    Path("notes.md").write_text(notes(CHANGELOG.read_text(encoding="utf-8"), version), encoding="utf-8", newline="\n")
    write_output(version=version, push=push, prerelease="true" if version.startswith("0.") else "false")


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    repo = os.environ["GITHUB_REPOSITORY"]
    try:
        if sys.argv[1:] == ["check"]:
            pr = load_pr(repo, int(os.environ["PR_NUMBER"]))
            level, warnings = check(pr, CHANGELOG.read_text(encoding="utf-8"))
            for text in warnings:
                print(f"::warning::{text}")
            print(f"Вага зміни: {level}")
        elif sys.argv[1:] == ["prepare"]:
            prepare(repo, os.environ.get("WANTED_VERSION", "").strip())
        else:
            sys.exit(__doc__)
    except Problem as problem:
        sys.exit(f"::error::{problem}")


if __name__ == "__main__":
    main()
