# Enshrouded Chest Sorter

[Українською](README.uk.md)

A small client mod for Enshrouded. The game's own Sort button starts to group
items by what they are: ore next to ore, bars next to bars, cooked food apart
from raw food. The groups and their order are a text file you can edit.

> **Status: 0.x, early.** Runs in the game in a single-player world. Sorting
> between chests is only a plan in the log so far. Back up your saves first.

## Why

The game sorts by category, ammunition type, rarity and then the internal item
number. Nearly all crafting materials share one category, so in a chest full of
materials the order is effectively random.

## Install

1. Close the game and back up your saves (see below).
2. Download the zip from [Releases](https://github.com/CodeNoob53/enshrouded-chest-sorter/releases).
3. Get [Ultimate ASI Loader](https://github.com/ThirteenAG/Ultimate-ASI-Loader/releases)
   (`Ultimate-ASI-Loader_x64.zip`) and put its `dinput8.dll` next to `enshrouded.exe`.
4. Put the `plugins` folder from the mod next to `enshrouded.exe` too.
5. Start the game, open a chest and press Sort.

`chest-sorter.log` in the same folder says whether the mod is active.
To uninstall, delete `chest-sorter.asi` from `plugins`. Version 0.1.0 was a
`dinput8.dll` of its own: replace it with the loader and delete the old
`chest-sorter.ini` next to the game.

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

## Trial: sorting between magic chests

This is only in the development version, and **it does not move or rename
anything yet**. Open a magic chest inside your base and press Sort. The chest
is sorted as usual, and `chest-sorter.log` shows the plan for all magic chests
of the base: every group gathered in one chest, the new name of each chest and
what would go where.

- A kind that fills a whole chest gets its own: `Maces` instead of `Weapons`,
  `Twigs` instead of `Wood`. The kinds are listed under `[subgroups]`.
- A group that needs several chests is divided by kinds: `Swords, Axes` here and
  `Bows, Staves` there instead of three chests of `Weapons`.
- If there are more groups than chests, groups of one category share a chest and
  it is named after the category: `Supplies`, `Resources`. The categories are
  listed under `[categories]`. A chest with groups that have nothing in common
  gets no name.
- A chest already named after a group (`Ore`, or `Ore, Metal`) keeps its name
  while only that is in it. If cloth has to join the ore, it becomes `Resources`.
  The names are listed in `chest-names.csv`.
- Names come from the texts of the game, in the language you play in. A few
  groups have no text in the game: they have English and Ukrainian names in
  `chest-names.csv`. To translate them or to rename any group, add a column with
  your language, for example `de` or `pt-BR`. It wins over the game's text. Save
  the file as UTF-8.
- Chests that do not accept deposits from the Quick Stack Station are left alone.
- Switches in `chest-sorter.ini`: `rename_chests = 0` gives no names at all,
  `rename_my_names = 0` never replaces a name a chest already has.
- `[balance]` and `[affinity]` say which groups like to share a chest, for
  example `Tools = Jewelry 80, Weapons 20`. No rebuild or restart needed.
- `assign = 0` limits the plan to chests you named yourself.
- `log_plan = 0` turns it off. If the game version is not recognised, it
  turns itself off and ordinary sorting keeps working.

## Good to know

- Only the order of stacks changes. Items, item ids and game files do not.
- The backpack uses the same sort routine, so it is affected too.
- Sorting probably runs on the host. On somebody else's server the mod may
  have no effect.
- If a game update changes the sort routine, the mod does not find it, writes
  that to the log and stays inactive.
- The mod is an ordinary ASI plugin, so it can share the loader with others. If
  another mod already uses `dinput8.dll`, the loader works under other names too,
  see its readme.

## Compatibility

| Mod   | Game revision | Steam build | Checked                            |
| ----- | ------------- | ----------- | ---------------------------------- |
| 0.2.0 | 1326332       | 27410447    | In the game, single-player, with Ultimate ASI Loader 10.1.4 |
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
