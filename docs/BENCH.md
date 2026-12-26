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

The bases are described in `tests/bench/bases.ini`. A base made by chance is
tried in 10 variants, the table shows the average. A number in brackets is the
baseline, `+` is better and `-` is worse.

| Column | Meaning, less is better |
| --- | --- |
| moved | stacks that change their chest, neither good nor bad |
| no space | stacks that belong in another chest, but it is full |
| foreign | stacks in a chest that is not meant for them |
| again | stacks that move once more when Sort is pressed two more times |
| nameless | chests with groups of different categories |
| scattered | how many chests more than needed hold a group |
| misnamed | stacks in a chest whose name, given by the player, promises something else |
| groups/chest | groups in one chest on average |

After every press the bench compares all items with the start. If one is lost
or doubled, it prints `BROKEN` and fails.

It does not show what only the running game can: saving, the screen, multiplayer.
