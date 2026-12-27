# Configuration

**English** · [Українська](CONFIGURATION.uk.md) · [Back to the readme](../README.md)

Both files are in the `plugins` folder. The mod reads them again on every sort:
save the file, press Sort, look at the result.

- [Switches](#switches)
- [Groups](#groups)
- [Subgroups](#subgroups)
- [Categories](#categories)
- [How a chest gets its name](#how-a-chest-gets-its-name)
- [Balance](#balance)
- [Names and translations](#names-and-translations)
- [Leaving a chest out](#leaving-a-chest-out)

Text after `;` is a comment. Group names in `chest-sorter.ini` are always
English, whatever language you play in.

## Switches

Section `[chests]`, `1` is yes and `0` is no.

| Option | `1` | `0` |
| --- | --- | --- |
| `snapshot` | with `log_plan`, save chest names and slots to `chest-sorter.snapshot` on each base sort | skip the snapshot |
| `log_plan` | write to the log what goes where | write only problems |
| `move_items` | sorting any magic chest of the base moves the items between all of them | nothing is moved. This is the default |
| `assign` | the mod decides what each chest is for | only chests named after a group take part |
| `rename_chests` | after moving, each chest is named after what lies in it. Needs `move_items = 1` | no name is changed |
| `rename_my_names` | a chest with a name is a chest like any other, its name is replaced or removed | the name stays and says what the chest takes |

With `rename_my_names = 0` a chest called `Ore` takes nothing but ore, and a
chest with a name that is not a group is left alone.

A chest whose groups have nothing in common has no name. The log tells every old and
new name. A name is plain text: all players see it in the language of the player whose
game runs the world.

## Groups

Section `[groups]`. The order of the lines is the order inside a chest. An item
belongs to the first line that matches it.

```ini
[groups]
Ore   = Material_*_Ore_*, Material_*_Ore
Metal = Material_*_Bar, Material_*_Bars
Tools = @Tools, Key_*
```

| Pattern | Matches |
| --- | --- |
| `*` | any text |
| `?` | any single character |
| `@Name` | a category of the game, like `@Weapons` |
| `!pattern` | keeps an item out of this line, written before the other patterns |

Patterns use the internal names of items. To list them for your copy of the game
(Python 3.14 or newer):

```
python tools/dump_items.py "<game folder>" items.csv
```

The default rules use crafting menus and recipes as a guide. Paper reed goes
with plant fibre in Cloth because both can make string. Trophies holds trophy
parts such as boss heads. Most other creature drops go to Animal parts.
Spider glands go to Alchemy because both recipes make potions.

The mod reads item names and categories at sort time. It does not load a
recipe database. When updating the defaults, keep your own switches in
`[chests]` and update `chest-names.csv` alongside the rules.

## Subgroups

Section `[subgroups]`: a narrower kind inside a group.

```ini
[subgroups]
Maces = Weapons: *_Mace*
Twigs = Wood: *_Twigs
```

A subgroup stays with its group until it fills a whole chest. Then it gets a
chest of its own: `Maces` instead of `Weapons`.

A group that needs several chests is divided by its subgroups: `Swords, Axes` in
one, `Bows, Wands` in another.

## Categories

Section `[categories]`: groups that belong together.

```ini
[categories]
Supplies = Potions, Consumables, Cooked food, Raw food
```

If there are more groups than chests, groups of one category share a chest.

## How a chest gets its name

| In the chest | Name |
| --- | --- |
| one item that fills it alone | `Goat bait` |
| one group | `Ore` |
| one subgroup that fills it | `Staves` |
| several kinds of one group | `Weapons` |
| several groups of one category | `Supplies` |
| groups with nothing in common | none |

When several assigned chests would share the same name, the mod lists the
groups in each chest after distribution, for example `Ore, Metal, Currency`.
For a single group it uses the kinds inside. The original name is used if
the list exceeds 256 UTF-8 bytes. A plan can still have identical names.

## Balance

With `pair_categories = Resources` in `[balance]`, when more groups need
space than there are free chests, a new resource chest reserves room for
its closest remaining partner if the whole partner fits. Its affinity must
exceed `same_category` plus the nonnegative part of `already_there`. When
sharing, a close neighbour helps unless another scores below `same_category`.
List category keys separated by commas or leave the value empty to disable.

When a group has to share a chest, every chest with enough room gets points and
the group goes where there are most. It is not a chance: the same chests always
give the same plan.

Section `[affinity]` says how well two groups go together, from 0 to 100. A pair
has to be written only once, and subgroups work too.

```ini
[affinity]
Tools = Jewelry 80, Armor 80, Weapons 20
```

Section `[balance]` has the general points.

| Option | Default | Counts when |
| --- | --- | --- |
| `same_category` | 50 | the groups are of one category and `[affinity]` does not mention them |
| `other_category` | 0 | the same, but the categories differ |
| `shared_chest` | 30 | the chest is shared by several groups anyway |
| `crowded` | 15 | taken away for every group the chest already holds. Not a limit |
| `already_there` | 10 | the group already lies there |
| `stability` | 50 | points for each stack transfer avoided by keeping the previous layout |

After a successful sort, the mod saves group assignments under
`plugins/chest-sorter-layouts/`. On restart it matches deposit-enabled
chests by exact coordinates and capacity. Names, list order and temporary
IDs can change. Identical arrangements at identical coordinates share a
file even in different worlds.

A changed set of chests, a damaged file or different `chest-sorter.ini`
contents trigger a fresh plan. Missing or duplicate positions limit reuse
to memory. To reset everything, close the game and move the layout folder
outside `plugins`. Protected names (`rename_my_names = 0`) disable reuse.

With positive `stability`, the sorter also tries that layout with the current
contents. If a shared chest fills up, it tries moving the smallest group that
frees enough slots. If no whole group fits, only the incoming group can
overflow into a related chest or a spare one.
A trial must fit everything and save moves. A trial with no transfers wins
immediately. Otherwise, saved moves times `stability` must reach
`same_category`. Set `stability = 0` to always plan from scratch.

## Names and translations

A name is taken from the first place that has one:

1. the column of your language in `chest-names.csv`,
2. the texts of the game, in the language you play in,
3. the column `en`.

```csv
group,game text,en,uk
Ore,,Ore,Руда
Bows,0xF70DB6CB,Bows,
```

To add a language, add a column such as `de` or `pt-BR`. Fill in only what you
want to change. The game has no text of its own for about a dozen groups, like
`Ore` or `Metal`: these are English until you translate them.

Save the file as UTF-8. The columns can be separated by commas, semicolons or
tabs.

## Leaving a chest out

Switch off deposits from the Quick Stack Station for that chest in the game. The
mod respects this switch.
