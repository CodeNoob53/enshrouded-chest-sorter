# Test bench

[Internals](INTERNALS.md) · [Back to the readme](../README.md)

Tries the mod without starting the game. The bench fills chests with real items,
presses Sort and shows how good the result is. Items are moved and sorted by the
functions of `enshrouded.exe`, which is only loaded, not started.

```
python tools/dump_game.py "<game folder>" build/game-data
build\Release\sorter_bench.exe "<game folder>\enshrouded.exe" build\game-data config tests\bench\bases.ini
```

The first command is needed once, and again after a game update. Its result
belongs to the game and must not be committed.

| Option | What it does |
| --- | --- |
| `--try "shared_chest=0"` | other settings of `[balance]` or `[affinity]`, separated by `;`. Can be repeated |
| `--show "First days"` | prints the chests of this base before and after |
| `--language 1` | English instead of Ukrainian |
| `--save` | makes the results the new baseline, `tests/bench/baseline.tsv` |

## Replay a base

With `log_plan = 1` and `snapshot = 1`, sorting a magic chest replaces
`plugins/chest-sorter.snapshot`. Copy it before pressing Sort again. It
includes player-chosen names, so keep it local. The log shows the in-session
entity ID and occupied/total slots. The row number can change between sorts.

```
build\Release\sorter_bench.exe "<game folder>\enshrouded.exe" build/game-data "<game folder>\plugins" "<game folder>\plugins\chest-sorter.snapshot" --show Snapshot
```

Use data from the same game build. The snapshot records the base after the game
sorts the opened chest and before the mod tidies the rest. It preserves slot
positions, quantities, deposit flags and whether a stack has its own instance.
The bench creates new entity IDs and does not reproduce equipment stats.
It simulates transfers even with `move_items = 0`. A snapshot is not a save backup.

## Adding loot

After three sorts the bench deposits up to three distinct new items from
groups already present into the first accepting chest with space. It sorts
twice more and checks totals including the deposit after each sort. With
no eligible loot or space, it skips this stage. Compare the same bases with
`--try stability=0 --try stability=10 --try stability=50`.

For snapshots, `--deposit 3 12345` requests one item of ID 12345 in chest
number 3 (one-based row in the snapshot). Existing equipment gets a new
instance. An existing mergeable item is rejected because its units cannot
be distinguished from the original stock. Use `--show Snapshot` to see both
post-deposit plans.

## Scenarios

The bases are described in `tests/bench/bases.ini`. A base made by chance is
tried in 10 variants, the table shows the average. A number in brackets is the
baseline, `+` is better and `-` is worse.

| Column | Meaning, less is better |
| --- | --- |
| old moved | transfers of pre-existing stacks across both post-deposit sorts |
| loot blocked | transfers without space on the first sort after the deposit |
| moved | stacks that change their chest, neither good nor bad |
| no space | stacks that belong in another chest, but it is full |
| foreign | stacks in a chest that is not meant for them |
| again | transfers on repeat presses without new loot, including the last press after the deposit |
| nameless | chests with groups of different categories |
| scattered | how many chests more than needed hold a group |
| groups/chest | groups in one chest on average |
| most groups | groups in the chest that holds the most of them |

After every press the bench compares all items with the start. If one is lost
or doubled, it prints `BROKEN` and fails.

It does not show what only the running game can: saving, the screen, multiplayer.
