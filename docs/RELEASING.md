# Versions and releases

[Back to the readme](../README.md)

Every merge into `main` starts the release workflow. The pull request controls
whether it publishes a build. The workflow lives in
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

The largest pending weight since the last public tag sets the target. A dev
build creates no tag, so a later fix retains the weight of a pending feature.
The first public preview locks the target until the final release. For example,
a medium change after 0.6.1 can go through 0.7.0-alpha.1, 0.7.0-alpha.2 and
0.7.0-rc.1 before becoming 0.7.0. Stages can be skipped. Going back from rc
to beta requires a new target.

## What to do in a pull request

Fill in both fields. For example, to test a feature internally use

```text
Вага зміни: середня
Тип релізу: dev
```

English field names are `Change weight` and `Release type`. Use one stage.

| Type | Result on main |
| --- | --- |
| `none` | No new release. Pair with `без ваги` or `none` for docs, tests and CI. |
| `dev` | A downloadable Actions artifact for 30 days. No public tag. |
| `alpha`, `beta`, `rc` | GitHub pre-release. Each stage starts at 1. |
| `release` | Stable GitHub release, including for 0.x. |

The PR field also accepts `prerelease` as shorthand for `beta`.
The owner can override either field using a `version:*` weight label or a
`release:*` type label (for example `version:medium` and `release:rc`).
External contributions require both labels.

The required `weight` check verifies the pair, stage order, and the change
history. Only changes touching `src/` or `config/` qualify for an automatic
release. For these changes, `fix` needs low, `feat` medium and breaking changes
high. The owner's weight label can downgrade the commit and path checks to
warnings for shipped files. Every nonzero weight needs a change under
`[Unreleased]` in [CHANGELOG.md](../CHANGELOG.md), including dev builds.

Before merging mod changes, test against the current game executable locally.

## What happens after the merge

1. The newest merged PR selects the stage. A maintenance PR with type `none`
   skips publication even with pending changes. Their weight is retained
   for the next build. Use a manual stage to publish pending work.
2. A preview gets its own tag and commit. Its notes come from `[Unreleased]`,
   which stays intact. A final release moves all these notes into a dated
   section with a comparison against the previous final tag.
3. The workflow builds and tests the mod, checks its version, and packages it.
   Only public releases push the commit and tag atomically and publish a zip
   with SHA256SUMS.txt. The protected main branch uses the release deploy key.
4. If publication stops after the push, rerun with `auto` and no target to
   finish that tag. Published versions are never overwritten.

## Builds between releases

Every PR has a test build in Checks → CI → Artifacts. Local and PR builds
use the next patch after a final tag or the current preview target. The
suffix `-dev.N+commit` counts commits since that tag. A dirty working tree
adds `-dirty`. Only share builds from clean sources.

After merging a dev PR, download the target-version build from Actions →
Release → Artifacts. Here N counts first-parent commits since the last final
tag, so numbers can skip. Rerunning the same commit keeps its version.

## Special cases

In Actions → Release → Run workflow, choose `main` and a stage. Leave the
target blank to follow the pending weight or promote the current preview
without another PR. Use `none` to skip that run. With `auto`, a supplied
target requests a final release. Enter only the numeric core, for example
`1.0.0`, to choose the first major release explicitly. A public release needs
nonempty notes. Repeating a preview stage without new changes does nothing.
