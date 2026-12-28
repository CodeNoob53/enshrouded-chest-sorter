# Enshrouded Chest Sorter

**English** · [Українська](README.uk.md)

[![CI](https://github.com/CodeNoob53/enshrouded-chest-sorter/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/CodeNoob53/enshrouded-chest-sorter/actions/workflows/ci.yml)
[![Release](https://img.shields.io/github/v/release/CodeNoob53/enshrouded-chest-sorter?include_prereleases)](https://github.com/CodeNoob53/enshrouded-chest-sorter/releases)
[![License](https://img.shields.io/github/license/CodeNoob53/enshrouded-chest-sorter)](LICENSE)

**Drop your loot in an unnamed magic chest and press Sort.** The mod
distributes it across the magic chests at your base. Ordinary chests and your
backpack keep the game’s usual sort order.

**The sorter labels chests and updates its labels as the contents change.**
Give a chest your own name to keep its contents there. The sorter organizes
it and adds more of the same items without taking anything out.
To let it manage both the contents and labels of all magic chests, set
`rename_chests = 1` under `[chests]` in `plugins/chest-sorter.ini`.

![Magic chests filled with logs, ingots and potions](docs/images/chest-sorter.png)

[Download for Windows x64](https://github.com/CodeNoob53/enshrouded-chest-sorter/releases) · [Installation](#installation) · [Settings](docs/CONFIGURATION.md)

## How sorting works

### Reserve a chest (`rename_chests = 0`)

You label a chest “Ore” and put copper ore in it. It has room for 10 more.
You bring back 50. The sorter adds 10 to that chest, then tops up any other
chests you named that contain copper ore. The rest goes to unlabeled chests
or those the sorter labeled.

**The contents determine what goes in.** A label like “Ore” will not attract
iron ore on its own. Put some iron ore inside once and the sorter can add
both kinds. An empty named chest stays empty.

If you named every chest, sorting only organizes each chest internally.
To return a chest to automatic distribution, name it `ECS AUTO` (any letter case)
and press Sort. The sorter
treats older labels it has no record of as yours.

### Let the sorter replace your labels (`rename_chests = 1`)

The sorter treats all eligible chests as unnamed. It can take items out of
any of them and replace or clear labels based on the new contents. Switch
back to `0` and the sorter still updates its own labels. Give a chest a
different name to protect it.

![Example of sorting mixed items across three magic chests](docs/images/plan.svg)

The sorter tries to preserve your layout across restarts. To exclude a chest
from distribution in either mode, disable its Quick Stack Station deposits.

### How we chose groups and subgroups

We compared the crafting menus for players, specialists and workstations,
then checked what each material is used to make. That’s why saw blades go
with station parts and a cat bowl goes with animal husbandry.

Groups determine which items share a chest. Subgroups keep similar items
together inside it. For example, animal feed and fishing bait each get
their own section. If fishing bait fills a whole chest, the sorter names
the chest after that subgroup.

## Installation

1. Close the game and [back up your saves](#where-are-my-saves).
2. If you already use [Ultimate ASI Loader x64](https://github.com/ThirteenAG/Ultimate-ASI-Loader/releases),
   keep it. Otherwise download `Ultimate-ASI-Loader_x64.zip` separately and put
   `dinput8.dll` next to `enshrouded.exe`. Check compatibility before replacing
   a DLL installed by another mod.
3. Download `enshrouded-chest-sorter-<version>.zip` from
   [Releases](https://github.com/CodeNoob53/enshrouded-chest-sorter/releases).
   Extract the `plugins` folder next to `enshrouded.exe`.

```text
Enshrouded/
├── enshrouded.exe
├── dinput8.dll
└── plugins/
    ├── chest-sorter.asi
    ├── chest-sorter.ini
    └── chest-names.csv
```

> [!IMPORTANT]
> **Upgrading from 0.6.1 or earlier?** Older INI files shipped with
> `rename_chests = 1`. To protect existing labels and contents, set it to `0`
> **before sorting**. The old `move_items` and `rename_my_names` keys are ignored.

**Uninstalling.** Close the game and remove `plugins/chest-sorter.asi`.
Items and names already saved in your world stay as they are.

## Settings

The supplied files work out of the box. To customize the sorter, edit the
existing lines in `plugins/chest-sorter.ini`, save and press Sort again.

Keep `assign = 1` to distribute surplus items and label chests.
To top up only chests you named, use `rename_chests = 0` and `assign = 0`.

[INI settings, examples and translations](docs/CONFIGURATION.md)

## Questions

### Can I lose items?

The sorter uses the game's transfer functions and checks item counts.
If the counts differ, it logs an error and disables transfers until restart.
Check your chests before sorting again. Keep backups of your world and characters.

### Where are my saves?

| | Folder |
| --- | --- |
| Worlds | `%USERPROFILE%\Saved Games\keen games\Enshrouded` |
| Characters | `<Steam>\userdata\<id>\1203620\remote` |

### Does it work in multiplayer?

Not tested. Sorting is done by the server, so on somebody else's server the mod
most likely has no effect.

### What happens after a game update?

The mod looks for the functions it needs. If one has changed, that part turns
itself off and says so in the log.

### Does it work with other mods?

Ultimate ASI Loader can load several `.asi` plugins. Compatibility depends on
the individual mod, especially if it also changes sorting. For mods that ship
their own `dinput8.dll`, check the author's installation instructions.

## Compatibility

| Mod | Game revision | Steam build | Checked |
| --- | --- | --- | --- |
| 0.6.1-dev.3+4a9b624 | — | — | single-player restart test, all 13 names retained and no repeated transfers |
| 0.4.0 | 1326332 | 27410447 | in the game, single-player, 13 magic chests, names stay after a restart |
| 0.3.0 | 1326332 | 27410447 | in the game, single-player, 13 magic chests, items moved |
| 0.2.0 | 1326332 | 27410447 | in the game, single-player, plan only |
| 0.1.0 | 1326332 | 27410447 | tests on the executable only |

[Full documentation on GitHub](https://github.com/CodeNoob53/enshrouded-chest-sorter/blob/main/README.md)

## Development

Needs Visual Studio 2022 with the C++ workload and CMake 3.21 or newer.

```
cmake -B build -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

The tests can also use your copy of the game. It is mapped into memory, not
started:

```
build\Release\sorter_tests.exe config\chest-sorter.ini "<game folder>\enshrouded.exe"
```

| Document | About |
| --- | --- |
| [Configuration](docs/CONFIGURATION.md) | all options |
| [Internals](docs/INTERNALS.md) | how the game sorts and where the mod steps in |
| [Test bench](docs/BENCH.md) | trying the mod on bases full of items without the game |
| [Releasing](docs/RELEASING.md) | versions and releases |
| [Changelog](CHANGELOG.md) | what has changed |

## License

[MIT](LICENSE). Unofficial, not affiliated with Keen Games.
