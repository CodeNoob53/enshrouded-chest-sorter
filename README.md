# Enshrouded Chest Sorter

[Українською](README.uk.md)

A small client mod for Enshrouded. The game's own Sort button starts to group
items by what they are: ore next to ore, bars next to bars, cooked food apart
from raw food. The groups and their order are a text file you can edit.

> **Status: 0.x, early.** The sort routine is tested against the real game
> executable, but the mod has not been verified in a running game yet.
> Back up your saves first.

## Why

The game sorts by category, ammunition type, rarity and then the internal item
number. Nearly all crafting materials share one category, so in a chest full of
materials the order is effectively random.

## Install

1. Close the game and back up your saves (see below).
2. Download the zip from [Releases](https://github.com/CodeNoob53/enshrouded-chest-sorter/releases).
3. Put `dinput8.dll` and `chest-sorter.ini` next to `enshrouded.exe`.
4. Start the game, open a chest and press Sort.

`chest-sorter.log` in the same folder says whether the mod is active.
To uninstall, delete `dinput8.dll`, `chest-sorter.ini` and `chest-sorter.log`.

Saves are in `%USERPROFILE%\Saved Games\keen games\Enshrouded` (worlds) and
`<Steam>\userdata\<id>\1203620\remote` (characters).

## Configure

Edit `chest-sorter.ini`. The order of the lines is the order in the chest, and
the first matching line wins:

```ini
[groups]
Ore   = Material_*_Ore_*, Material_*_Ore
Metal = Material_*_Bar, Material_*_Bars
```

The file is read again on the next sort, so there is no need to restart.
To list the internal item names of your copy of the game (Python 3.14+):

```
python tools/dump_items.py "<game folder>" items.csv
```

## Good to know

- Only the order of stacks changes. Items, item ids and game files do not.
- The backpack uses the same sort routine, so it is affected too.
- Sorting probably runs on the host. On somebody else's server the mod may
  have no effect.
- If a game update changes the sort routine, the mod does not find it, writes
  that to the log and stays inactive.
- It uses `dinput8.dll`, so it can sit next to the `dbghelp.dll` variant of
  Enshrouded Mod Loader, but not next to its `dinput8.dll` variant.

## Compatibility

| Mod   | Game revision | Steam build | Checked                            |
| ----- | ------------- | ----------- | ---------------------------------- |
| 0.1.0 | 1326332       | 27410447    | Sort routine in the executable only |

## Build

Visual Studio 2022 with the C++ workload and CMake 3.21+:

```
cmake -B build -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

To also test against your game, which is mapped but not started:

```
build\Release\sorter_tests.exe config\chest-sorter.ini "<game folder>\enshrouded.exe"
```

How it works: [docs/INTERNALS.md](docs/INTERNALS.md).
Versions and releases: [docs/RELEASING.md](docs/RELEASING.md).

## License

[MIT](LICENSE). Unofficial, not affiliated with Keen Games.
