# Versions and releases

[Back to the readme](../README.md)

A release comes out by itself after a pull request is merged into `main`. The
number, the change history, the tag and the archive are all made by
[release.yml](../.github/workflows/release.yml).

- [The number](#the-number)
- [What to do in a pull request](#what-to-do-in-a-pull-request)
- [What happens after the merge](#what-happens-after-the-merge)
- [Builds between releases](#builds-between-releases)
- [Special cases](#special-cases)

## The number

Versions follow [Semantic Versioning](https://semver.org). Which number grows
depends on the weight of the change.

| Weight | Change | Until 1.0 | From 1.0 |
| --- | --- | --- | --- |
| `low` | a fix, better rules, a new game build | 0.2.0 → 0.2.1 | 1.4.2 → 1.4.3 |
| `medium` | a new feature | 0.2.1 → 0.3.0 | 1.4.2 → 1.5.0 |
| `high` | old settings or the old way to install stop working | 0.3.1 → 0.4.0 | 1.4.2 → 2.0.0 |
| `none` | documentation, tests, workflows | no release | no release |

If several changes are released together, the heaviest one counts. Versions below
1.0 are marked as pre-releases.

## What to do in a pull request

1. Write the weight into the description, the template has a line for it:
   `Вага зміни: середня` or `Change weight: medium`.
2. If the weight is not `none`, describe the change under `[Unreleased]` in
   [CHANGELOG.md](../CHANGELOG.md), in the form of
   [Keep a Changelog](https://keepachangelog.com).

The owner of the repository can set a label `version:low`, `version:medium`,
`version:high` or `version:none`. The label wins over the description. A pull
request of anybody else needs the label: the author only proposes.

The check `weight` stops a pull request that

- has no weight, or no label from the owner if it is not the owner's,
- changes the mod and has a smaller weight than its commits say: `feat` is at
  least `medium`, `fix` at least `low`, and `!` after the type is `high`,
- changes `src/` or `config/` and says `none`,
- needs a release and has no entry in the change history.

With a label the second and the third only warn.

Before merging, run the tests against the current game executable. GitHub cannot
do this, the game is not in the repository.

## What happens after the merge

1. The weights of all pull requests merged since the last tag are collected.
2. `[Unreleased]` becomes the section of the new version with the date.
3. The mod is built and tested, the zip and `SHA256SUMS.txt` are made.
4. The commit `chore: release X.Y.Z` and the tag are pushed, both or none.
5. The GitHub Release is published.

If something fails up to step 3, nothing has been published. Fix it with another
pull request, or run the workflow again. If step 5 fails, the next run finishes
the same version.

A published version is never replaced. A mistake is fixed in the next one.

## Builds between releases

The version is not written in any file, it is counted from the tags. A build that
is not a release is called `X.Y.Z-dev.N+commit`: the next patch version, the number
of commits since the last tag, and the commit. `-dirty` at the end means that the
sources were changed after the commit; such a build is not given to anybody.

Every pull request has a ready build under Checks → CI → Artifacts, to try it in
the game before merging.

## Special cases

- **Version 1.0.0** is a decision and not a weight: Actions → Release → Run
  workflow, and enter `1.0.0`.
- **Pushing to `main`** is closed for people. Only the release workflow may do it,
  with the deploy key from the secret `RELEASE_DEPLOY_KEY`.
