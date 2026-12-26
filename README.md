# Enshrouded Chest Sorter

**English** · [Українська](README.uk.md)

[![CI](https://github.com/CodeNoob53/enshrouded-chest-sorter/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/CodeNoob53/enshrouded-chest-sorter/actions/workflows/ci.yml)
[![Release](https://img.shields.io/github/v/release/CodeNoob53/enshrouded-chest-sorter?include_prereleases)](https://github.com/CodeNoob53/enshrouded-chest-sorter/releases)
[![License](https://img.shields.io/github/license/CodeNoob53/enshrouded-chest-sorter)](LICENSE)

A mod for [Enshrouded](https://store.steampowered.com/app/1203620/Enshrouded/)
that makes the game's own **Sort** button group items by what they are, and
works out how to share them between all magic chests of your base.

![Three mixed chests become three chests with one kind of items each](docs/images/plan.svg)

> [!IMPORTANT]
> Sorting **inside** a chest works. Sorting **between** chests, shown above, is
> a preview: the mod writes the plan to a log and moves nothing yet.

## Features

| | Status |
| --- | --- |
| Sort a chest or the backpack by groups: ore, bars, cooked food, potions… | works |
| Plan for all magic chests of the base, without opening each of them | preview, log only |
| Names of chests in the language you play in | preview, log only |
| Your own groups, names, translations and balance in text files | works |
| Really moving items and renaming chests | [planned](https://github.com/users/CodeNoob53/projects/2) |

The game itself sorts by category, rarity and item number. Nearly all crafting
materials share one category, so a chest full of them ends up in a random order.

## Installation

The mod is a plugin and does not start on its own. It **needs
[Ultimate ASI Loader](https://github.com/ThirteenAG/Ultimate-ASI-Loader)**, a
separate free program that loads plugins into the game.

| File | Belongs to | What it does |
| --- | --- | --- |
| `dinput8.dll` | **Ultimate ASI Loader** | the game picks it up on start, and it loads the plugins from the `plugins` folder |
| `plugins\chest-sorter.asi` | **this mod** | sorts the chests |

1. Close the game and [back up your saves](#where-are-my-saves).
2. **The loader.** Get `Ultimate-ASI-Loader_x64.zip` from
   [its page](https://github.com/ThirteenAG/Ultimate-ASI-Loader/releases)
   and put the `dinput8.dll` from it next to `enshrouded.exe`. Skip this step if you
   already have it for other mods.
3. **The mod.** Get the archive from
   [Releases](https://github.com/CodeNoob53/enshrouded-chest-sorter/releases)
   and put its `plugins` folder there too.

```
Enshrouded\
├─ enshrouded.exe
├─ dinput8.dll             the loader
└─ plugins\
   ├─ chest-sorter.asi     the mod
   ├─ chest-sorter.ini     groups and switches
   └─ chest-names.csv      names and translations
```

> [!NOTE]
> The mod does not contain a `dinput8.dll` and does not replace one. No file of the
> game is changed either: `dinput8.dll` is a part of Windows, not of the game. The
> loader only takes its place in the game folder and passes the calls on to the
> real one.

**Update from 0.1.0:** only that version was a `dinput8.dll` itself. Replace it with
the loader and delete the old `chest-sorter.ini` next to the game.

**Uninstall:** delete `plugins\chest-sorter.asi`. The loader can stay for other mods.

## Usage

Open a chest and press **Sort**.

If it is a magic chest near your flame altar, the plan for the whole base
appears in `plugins\chest-sorter.log`:

```
Chests of this base: 3
    #1031 "Supplies": 22 of 24 slots used, new name, now none, groups: [Raw food] [Potions] [Supplies]
    #1129 "Ore": 23 of 24 slots used, groups: [Ore]
    #1032 "my box": 3 of 24 slots used, name is not a group, left alone
Would move: 1 stacks
    25 x Material_T2_Ore_Copper: #1031 "Supplies" -> #1129 "Ore"
Nothing was moved, this version only writes the log
```

## Settings

Everything is in two text files. They are read again on every sort, so there is
no need to restart the game.

| I want to… | Where |
| --- | --- |
| change the groups or their order | `[groups]` in `chest-sorter.ini` |
| keep the names I gave to chests | `rename_my_names = 0` |
| decide which groups share a chest | `[affinity]` |
| translate or rename a group | `chest-names.csv` |
| turn the plan off | `log_plan = 0` |

All options with examples: **[Configuration](docs/CONFIGURATION.md)**.

## Questions

### Can I lose items?

The mod only changes the order in which the game puts items back into a chest.
It does not touch items, their numbers or game files. It is still an early
version, so keep a backup.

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

- **Plugins, `.asi` files:** yes. They all sit in `plugins` and one loader loads
  them all.
- **A mod that is a `dinput8.dll` itself:** it takes the place of the loader. Rename
  the file of that mod to `dinput8Hooked.dll` and put the `dinput8.dll` of the loader
  next to it. The loader starts both that mod and the plugins.

## Compatibility

| Mod | Game revision | Steam build | Checked |
| --- | --- | --- | --- |
| 0.2.0 and newer | 1326332 | 27410447 | in the game, single-player, Ultimate ASI Loader 10.1.4 |
| 0.1.0 | 1326332 | 27410447 | tests on the executable only |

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
| [Releasing](docs/RELEASING.md) | versions and releases |
| [Changelog](CHANGELOG.md) | what has changed |

## License

[MIT](LICENSE). Unofficial, not affiliated with Keen Games.
