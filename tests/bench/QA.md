# Chest distribution QA

Run from the repository root with a compiled Release bench and a compatible
local game executable and data dump. The simulator uses a fake world. It
does not start the game or write to saves. Keep the CSV files outside Git.

```powershell
$bench = "build/Release/sorter_bench.exe"
$exe = Join-Path $game "enshrouded.exe"
$data = Join-Path $game "audit/data"
python tests/bench/qa.py $bench $exe $data config "$env:TEMP/qa.csv"
python tests/bench/qa.py $bench $exe $data config "$env:TEMP/repeat.csv" --settle --case 16-small-full-resources --strict
& $bench $exe $data config tests/bench/rare.ini --details --show "Ore with metal"
python tests/bench/thresholds.py
```

Set `$game` to the installed game folder first. To replay a particular
variant with full item names, use the generated case definition from
`qa.matrix()` in a bases INI with `exact = 1`. Run the bench with
`--settle --details --show "case name" --variant 3`. Variants are zero-based.
Changing config, item data or the game version can change the generated loot.

## Sampling and checks

The matrix uses the full Cartesian product of these factors.

- 2, 3, 5, 9 or 16 chests
- 8 slots each, 24 slots each, or a repeating sequence of 8, 40 and 24
- Light, half, one free slot, or full before combining stacks. The two
  lighter loads have floors of 11 and 12 stacks to represent all groups.
- Ore, weapons, multiple resources, mostly weapons, or six categories

The 300 combinations have ten deterministic item and placement variants
each. Another 15 cases put a group of non-stackable weapons one slot below,
at and one slot above a chest's capacity, with a separate ore stack.
The boundaries cover sizes 8, 16, 24, 32 and 40. This is coverage of
defined inputs, not a probability sample of player worlds.

The bench checks item quantities by ID and instance, transfer errors,
protected sources, deposit permissions and final slot order. The normal
run sorts three times, adds up to three items if possible, then sorts twice.
The CSV records moves in `press0` through `press4`. A zero in `deposited`
means that the deposit phase was skipped. `old` counts pre-existing stacks
moved in that phase. A nonzero `stuck` means a requested move had no
destination. Check the resulting contents before treating it as a bug.

The metrics exclude protected storage. `single` counts one-stack chests.
`scattered` compares the number of chests holding a group with the minimum
needed given the available sizes, ignoring competition. `nameless` measures
cross-category mixing, including intentional pairings.

In settle mode there are no deposits. The bench stops at the first repeat
with zero moves or after 12 sorts. `period` identifies a repeated per-chest
multiset of item IDs, instance IDs and quantities while items are moving.
Columns for unexecuted presses default to zero. Use `--strict` for a failure
on any repeat movement in normal mode or a cycle or continued movement at
the limit in settle mode. Conservation and transfer errors always fail.

## Cases to retain

The following cases reproduced on the development build based on 13cc5d6
with category pairing enabled. Run them again after planner changes.

| Case | Variant | Observed behavior |
| --- | --- | --- |
| 16-small-full-resources | 3 | Two scrap stacks alternate between chests 5 and 11 |
| 16-standard-last-resources | 8 | Two-state cycle, 11 moves per sort |
| 16-standard-full-resources | 1, 8 | Two-state cycles, 4 and 11 moves per sort |
| 16-mixed-last-resources | 5 | Two-state cycle, 16 moves per sort |
| 16-mixed-light-ore | 3 | A silver ore stack has no assigned destination despite empty storage |
| 16-standard-light-ore | 3 | Celestial ore needs another sort |

The following additional high-pressure cases exposed overflow transfers
during development. Keep them in the cycle check even when the first
three presses appear stable.

| Case | Variant | What to check |
| --- | --- | --- |
| 16-standard-full-dominant | 1 | A tool must not alternate between two overflow chests |
| 16-mixed-last-dominant | 7, 8 | Recheck after the third press |
| 16-mixed-full-mixed | 8 | One unplaced stack must not cause a cycle |

For the shipped 25/10 thresholds and one-stack floor, the C++ tests cover
both sides of each boundary on five chest sizes with a saved layout.
Run `rare.ini` separately to check one ore stack with compatible metal,
a lone ore stack, an empty base, a workshop and protected storage.
A separate chest is legitimate if there is no compatible space.

## Threshold experiment

`thresholds.py` is an independent model of one related chest and one
available chest of equal capacity. Existing contents occupy 25%, 50%, 75%
or 100% of the shared chest. Growing, shrinking and oscillating loads
exercise both thresholds. Lack of space always overrides preferences.
The optional floor returns the last stack to shared storage when possible.
`relocated` counts existing stacks moved between chests on a change of
role. These estimates do not measure the game transfer engine.

The design uses [NIST combinatorial test guidance](https://csrc.nist.gov/pubs/sp/800/142/final),
[ISTQB boundary analysis](https://istqb.org/wp-content/uploads/2024/11/ISTQB-CTFL_Syllabus_2018_v3.1.1.pdf)
and [stateful testing with invariants](https://hypothesis.readthedocs.io/en/latest/stateful.html).
