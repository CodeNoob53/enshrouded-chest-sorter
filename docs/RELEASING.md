# Versions and releases

- Versions follow [Semantic Versioning](https://semver.org). Until 1.0 the
  releases are marked as pre-releases.
  - **patch**: fixes, updated rules, support for a new game build
  - **minor**: new features, new options in the ini
  - **major**: an existing `chest-sorter.ini` stops working
- [CHANGELOG.md](../CHANGELOG.md) follows
  [Keep a Changelog](https://keepachangelog.com).
- The version is defined once, in `project(... VERSION ...)` in
  `CMakeLists.txt`. It ends up in the DLL properties and in the log together
  with the commit, so every build can be traced to its source.
- Binaries are never committed. GitHub Actions builds them from the tag and
  attaches the zip and `SHA256SUMS.txt` to the GitHub Release.
- A published version is never replaced. A mistake is fixed in the next one.

## Making a release

1. Run the tests against the current game executable.
2. Set the version in `CMakeLists.txt`.
3. In `CHANGELOG.md` rename `Unreleased` to `[X.Y.Z] - YYYY-MM-DD`.
4. Update the compatibility table in `README.md`.
5. Commit as `chore: release X.Y.Z`, wait for CI, then tag:

   ```
   git tag -a vX.Y.Z -m "vX.Y.Z"
   git push origin vX.Y.Z
   ```

The release workflow stops if the tag, `CMakeLists.txt` and the changelog
disagree.
