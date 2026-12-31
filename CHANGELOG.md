# Changelog

The format is based on [Keep a Changelog](https://keepachangelog.com), and the
project follows [Semantic Versioning](https://semver.org).

## [Unreleased]

### Fixed

- Reuse saved group assignments after chest upgrades, even if the game changes chest IDs.
- Keep automatic labels when a chest is upgraded in place with its name intact.
- Use configurable subgroup families and pair scores when sharing chests,
  including melee and ranged weapons and the preference for wands with staves.
- Keep related small groups together with configurable split and merge
  thresholds. Avoid transferring stacks back and forth between a group
  and its own subgroups. Reuse available slots when subgroup storage fills.
- Give larger groups priority when splitting mixed chests. Reuse a chest
  the sorter named if its only stack fits alongside related items.
- Write logs and chest snapshots only in development builds. Public releases
  and previews leave existing diagnostic files untouched.
- Return overflow stacks from shared chests when space opens in a dedicated
  chest, even if the saved layout accepts the group in both places.
- Use the final distribution to resolve duplicate chest names. A chest
  regains its short name in the same sort that makes the name unique.

### Added

- Group categories by occupied slots on small bases. Configure which
  categories share a chest in `[category_pairs]` and where excess groups
  go in `[overflow]`. Add both sections when upgrading an existing INI.
- Keep same-name items together in magic chests, rarest first, then highest
  level. Read each copy’s rarity even when several copies share one item ID.
  Verify the final slot order and retry affected chests once if needed.
- Split mixed chests into available empty chests after top-ups and overflow.
  Reuse an existing layout when adding empty, unnamed chests to a matching base.

### Changed

- Group workstations with their components, keep dyes with resources and
  put secret doors with furniture. Add more precise labels for tools,
  spells, seedlings, cooking ingredients and furnishings.
- Separate animal husbandry from food and supplies. Keep fishing bait,
  taming bait, feed, pet bowls and animal beds with animals. When upgrading
  a custom INI, update the groups, subgroups, categories and affinities.
- Sorting a magic chest now distributes items immediately. The old `move_items`
  setting is ignored, including on upgrades. Ordinary chests and backpacks use
  the game’s sort order.
- Keep track of chests when the sorter clears its own label for mixed items.
- Name a chest `ECS AUTO` to return it to automatic sorting. Letter case does not matter.
- Use `rename_chests` as the only naming switch. The new default (0)
  protects player labels and tops up those chests by matching item ID.
  The sorter remembers its own labels across restarts and updates them. Stacks
  split to fill available space before distributing any surplus.
- Set `rename_chests = 1` for automatic placement and labeling across all
  eligible chests. Check older INI files before sorting. They shipped
  with this setting enabled. The old `rename_my_names` key is ignored.

## [0.6.1] - 2026-12-27

### Changed

- Separate chest renaming from item transfers by one server tick. Skip
  unreadable names and names edited after the sort was planned.

## [0.6.0] - 2026-12-27

### Added

- Remember automatic chest assignments across restarts by position and capacity.

### Changed

- Reduce reshuffling after deposits by reusing the last sorted layout in memory.
  Adjust the preference with `stability` in `[balance]`.

## [0.5.0] - 2026-12-27

### Added

- Replay the latest magic chest layout with sorter_bench. The log includes
  chest IDs and occupied slots. Set `snapshot = 0` to skip the local export.

### Changed

- Reserve room for related resources, separate gold coins from terrain and
  use the contents to distinguish chests with the same category name.
- Group creature drops and crafting materials by use. Separate animal bait,
  antidotes and poison spells, and recognise more statues, cabinets and thrones.
- Sort the summoning staff with tools, wallpaper recipes with furniture and
  piglet feed with other feed. Snowballs no longer count as fireworks.

## [0.4.0] - 2026-12-26

Game revision 1326332 (Steam build 27410447). The names were checked in a running
single-player game with 13 magic chests, also after a restart, not in multiplayer.

### Added

- The chests get their names in the game: after moving, each one is called after what
  lies in it. A chest whose groups have nothing in common loses its name. The game
  itself keeps the names, so they are saved and sent to the other players. The log
  tells every old and new name. `rename_my_names = 0` keeps the names you gave,
  `rename_chests = 0` changes none.

### Changed

- Kinds of a group lie together inside a chest: all maces, then all bows, whatever
  their tiers are.
- One press puts every magic chest of the base in order, not only the opened one and
  those that got something. Needs `move_items = 1`.
- A chest with several kinds of one group is named after the group, `Weapons` instead of
  `Wands, Bows, Maces`.

## [0.3.0] - 2026-12-26

Game revision 1326332 (Steam build 27410447). Moving was checked in a running
single-player game with 13 magic chests, not in multiplayer.

### Added

- Items are really moved: sorting any magic chest of a base shares them out between
  all of them. Off by default, `move_items = 1` in `[chests]` switches it on. The game
  moves the items itself, a step works completely or is taken back, and everything is
  counted afterwards.
- An item that fills a whole chest gives the chest its name.
- `crowded` in `[balance]`: a chest with many groups is less willing to take another
  one. It is not a limit.
- `!pattern` keeps items out of a group.
- New groups: animal husbandry, fishing bait, throwables, runes, crafting materials.
- A test bench tries the mod on bases full of real items without starting the game,
  see `docs/BENCH.md`.

### Changed

- The groups follow the crafting menus of the game: improved potions are potions,
  archaic essences are essences, torches are tools, trophies for the wall are
  furniture. Parts of monsters lie with the trophies, flint with stone and rubble.
- Tools share a chest with weapons rather than with rings, salt with food.
- A name the player gave to a chest no longer decides what lies in it. With
  `rename_my_names = 0` it still does.
- The log shows item names of the game and numbers the chests from 1, in Ukrainian or
  English.

### Removed

- The groups `Animal food` and `Other ammunition`, the subgroup `Farm animals` and the
  option `named_chest`. In an old `chest-sorter.ini` the option is ignored.

### Fixed

- Sorting once more leaves the items where they are. In rare cases a few stacks still
  move.
- One small chest no longer makes the mod divide the groups finer everywhere.

## [0.2.0] - 2026-12-26

Game revision 1326332 (Steam build 27410447). The plan was checked in a running
single-player game with 12 magic chests.

### Added

- Trial of sorting between magic chests: sorting a magic chest inside a base
  writes a plan to `chest-sorter.log`. Every group is gathered in one chest and
  the chest gets its name. Nothing is moved or renamed yet.
- Subgroups such as maces, bows, twigs or iron ore. One that fills a whole
  chest gets a chest with its own name.
- Categories such as supplies or resources name a chest that several groups
  share. A chest without a common category gets no name.
- `[balance]` and `[affinity]` sections: points that decide which groups share a
  chest.
- `[chests]`, `[subgroups]` and `[categories]` sections in `chest-sorter.ini`.
- Names of groups in the language of the game, taken from its own texts.
  `chest-names.csv` fills the gaps and holds custom names and translations.

### Fixed

- Seedlings are a group of their own again, they were sorted as furniture.

### Changed

- The mod is now an ASI plugin, `plugins/chest-sorter.asi`, and needs Ultimate
  ASI Loader. It no longer replaces `dinput8.dll` itself.
- `chest-sorter.log` keeps earlier runs and shows the time. It starts over at 1 MB.
- Every build between releases has its own version, like `0.2.0-dev.5+1a2b3c4`.

## [0.1.0] - 2026-12-25

Game revision 1326332 (Steam build 27410447). Not yet verified in a running game.

### Added

- The game's Sort button groups items by the rules in `chest-sorter.ini`.
- Default groups for weapons, armor, food, materials, building parts and more.
- The ini file is read again after every edit, without restarting the game.
- The mod stays inactive if it does not recognise the game version.
- `tools/dump_items.py` lists the internal item names of the installed game.

[Unreleased]: https://github.com/CodeNoob53/enshrouded-chest-sorter/compare/v0.6.1...HEAD
[0.6.1]: https://github.com/CodeNoob53/enshrouded-chest-sorter/compare/v0.6.0...v0.6.1
[0.6.0]: https://github.com/CodeNoob53/enshrouded-chest-sorter/compare/v0.5.0...v0.6.0
[0.5.0]: https://github.com/CodeNoob53/enshrouded-chest-sorter/compare/v0.4.0...v0.5.0
[0.4.0]: https://github.com/CodeNoob53/enshrouded-chest-sorter/compare/v0.3.0...v0.4.0
[0.3.0]: https://github.com/CodeNoob53/enshrouded-chest-sorter/compare/v0.2.0...v0.3.0
[0.2.0]: https://github.com/CodeNoob53/enshrouded-chest-sorter/compare/v0.1.0...v0.2.0
[0.1.0]: https://github.com/CodeNoob53/enshrouded-chest-sorter/releases/tag/v0.1.0
