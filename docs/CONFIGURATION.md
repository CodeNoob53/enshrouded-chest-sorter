# Configuration

**English** · [Українська](CONFIGURATION.uk.md) · [Back to the readme](../README.md)

Edit `plugins/chest-sorter.ini` for sorting rules and `plugins/chest-names.csv`
for names and translations. Save as UTF-8 and press Sort again. The mod reads
chest names when sorting the base.

- [Switches](#switches)
- [Groups](#groups)
- [Subgroups](#subgroups)
- [Categories](#categories)
- [How a chest gets its name](#how-a-chest-gets-its-name)
- [Balance](#balance)
- [Names and translations](#names-and-translations)
- [Leaving a chest out](#leaving-a-chest-out)

Edit existing lines and preserve the spelling and case of section names and
keys. Text after `;` is a comment. Rule examples show excerpts. Keep the
other lines in each section.

## Switches

Press Sort in a magic chest to distribute items across your base immediately.
Ordinary chests and your backpack use the game’s usual sort order.

Use `1` for on and `0` for off. The four switches under `[chests]` at
the end of [chest-sorter.ini](../config/chest-sorter.ini) ship with these values.

```ini
[chests]
rename_chests   = 0
assign          = 1
snapshot        = 1
log_plan        = 1
```

### Names and transfers

| `rename_chests` | `assign` | What happens when you press Sort |
| --- | --- | --- |
| 0 | 1 | Top up chests you named. Distribute surplus among the others and label them by contents. |
| 0 | 0 | Only top up chests you named. Surplus stays in the source chest. Labels stay unchanged. |
| 1 | 0 or 1 | Redistribute across all eligible chests and update their labels. Existing names have no influence. |

With `rename_chests = 0`, chests you named are sorted internally and never give
items away. Only matching item types enter. If “Wood” contains only twigs,
it accepts more twigs but no logs. Empty chests you named take nothing.

The sorter can split 50 copper ore into 10 for one chest you named and 15 for
another. With `assign = 1` the remaining 25 enter automatic distribution.
With `assign = 0` they stay in the source chest. Items with individual state
are never split.

With `rename_chests = 1` the mod can replace or clear any label. Switching
back to `0` still lets the sorter update its own labels.

### How the sorter recognizes its labels

After the game confirms a rename, the sorter saves the position, capacity
and exact label in a `.name` file in `plugins/chest-sorter-layouts/`.
These records survive restarts and changes to the INI, including `stability`.
Upgrading a chest in place keeps automatic sorting active if the label
still matches. The sorter updates the recorded capacity.
When the sorter clears a label because the contents have no common name,
it keeps managing that chest. Giving it a personal label still protects it.

Give a chest a different name and press Sort. At `0` the sorter protects
your new label and the contents. The game rejects blank names. With `assign = 1`,
name the chest `ECS AUTO` (case-insensitive) and press Sort to return it to automatic
distribution. The sorter can now take items out and replace the command
using the same rules as for an unnamed chest. Other player labels stay protected.

If the record is missing, including after an upgrade
from an older version, the sorter treats the existing label as yours.

Retyping the same label is indistinguishable from leaving it alone. This
also applies to a replacement chest or one in another world with the same
position and label and an equal or larger capacity.

### Diagnostics

Only `dev` builds write logs and chest snapshots. Public releases,
including `alpha`, `beta` and `rc`, ignore both settings and leave
existing diagnostics untouched. All builds still remember chest layouts
and labels assigned by the sorter.

- `log_plan = 1` logs transfers, name changes, chest coordinates and capacity
  problems in `plugins/chest-sorter.log`. At `0` status messages and errors
  are still logged.
- `snapshot = 1` requires `log_plan = 1`. Each base sort overwrites
  `plugins/chest-sorter.snapshot` with names and contents before transfers.
  The [test bench](BENCH.md) uses this file. It cannot restore your world.

Turning both switches off still allows transfers.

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

**Example edit.** To put ore before tools, move the entire `Ore` line above
`Tools`. Keep `Alchemy = Material_*` below specific materials and
`Everything else = *` last. A broad rule placed earlier catches those items
first. Patterns ignore ASCII letter case.

## Subgroups

Section `[subgroups]`: a narrower kind inside a group.

```ini
[subgroups]
Maces = Weapons: *_Mace*
Twigs = Wood: *_Twigs
```

Subgroup rules run within the selected parent group. Their order controls
the order inside that group. For example, move the `Logs` line above `Twigs`
to put logs before twigs within `Wood`.

In magic chests, items with the same name within a subgroup sit together,
rarest first. Higher levels come first when rarities match. For example,
a legendary level 5 staff comes before an epic level 7 staff of the same
name. The sorter checks each copy separately, even
when two copies share an item ID. If instance details are unavailable, it
uses the rarity from the game catalog.

When a subgroup fills a typical chest, it can get its own chest and name,
such as “Maces”. The sorter uses the middle capacity in a sorted list of
eligible chests. Weapons spread over several chests might be labeled
“Swords, Axes” and “Bows, Wands”.

### Which subgroups share a chest

When weapons span several chests, the sorter tries to separate melee and
ranged weapons. Within ranged weapons, wands prefer staves over bows.

```ini
[subgroup_families]
Melee = Daggers, Great swords, Swords, Great axes, Axes, Maces, Hammers
Ranged = Bows, Wands, Staves

[affinity]
Wands = Staves 100
```

Use any family name on the left and names from `[subgroups]` on the right.
List each subgroup once. Unlisted subgroups are neutral.

The sorter compares the sum of pair scores relative to `same_category`
within a parent group. Ties favor fewer pairs from different families.
It moves a subgroup only if the entire subgroup fits. Five wands stay
together if the chest with staves has only four free slots.
This check also applies to saved layouts. It only refines chests holding
subgroups of a single group. Mixed chests keep their space for overflow.

## Categories

Section `[categories]`: groups that belong together.

```ini
[categories]
Supplies = Potions, Consumables, Cooked food, Raw food
```

When chests are scarce, the sorter favors groups in the same category.
Here `Supplies` defines a category for the mod. A pattern such as `@Weapons`
in `[groups]` reads a category from the game.

`Animal husbandry` includes animals, feed, taming bait and fishing bait.
As in the Farmer’s crafting menu, animal feeders, pet bowls and animal beds
belong with animal care. Ordinary dishes and decorative pillows stay in
`Furniture`. Fishing bait has its own subgroup. When space allows, the
sorter keeps animal care separate from food and other supplies.

We checked the default groups against player, specialist and workstation
crafting menus, including recipes that use each material. Saw blades go
with other station parts in `Workshops` because they are used to assemble
the table saw. Colour palettes go in `Dyes` under `Resources`, and secret
doors go with `Furniture`.

At sort time the mod reads the INI rules. The first match wins. Keep
`Workshops` above the `@Materials` catch-all so it can claim saw blades.

## How a chest gets its name

These rules apply to chests the sorter labels automatically.

| In the chest | Name |
| --- | --- |
| one item that fills it alone | `Goat bait` |
| one group | `Ore` |
| one subgroup that fills it | `Staves` |
| several kinds of one group | `Weapons` |
| several groups of one category | `Supplies` |
| groups with nothing in common | none |

The sorter names chests after it finishes assigning items. If splitting
a mixed chest leaves only one chest called “Supplies”, that chest gets the
short name in the same sort, even if its own contents stayed the same.

When several assigned chests would share the same name, the mod lists the
groups in each chest after distribution, for example `Ore, Metal, Currency`.
For a single group it uses the kinds inside. The original name is used if
the list exceeds 256 UTF-8 bytes. A plan can still have identical names.

## Balance

During automatic assignment, a chest with room for the whole group takes
priority. Scores break the tie between comparable candidates. They express
preferences rather than probabilities. These are the shipped values.

```ini
[balance]
pair_categories = Resources
same_category   = 50
other_category  = 0
shared_chest    = 30
crowded         = 15
stability       = 50
already_there   = 10
```

| Option | Effect |
| --- | --- |
| `pair_categories` | Comma-separated category keys. When groups outnumber free chests, the sorter tries to reserve space for a close partner in the same category. Leave the value empty to disable reservations. |
| `same_category` | Default score for groups in one category or subgroups of one parent with no explicit pair. Also the threshold for layout reuse. |
| `other_category` | Default score for other pairs. Zero still permits sharing. |
| `shared_chest` | Bonus for a chest already shared by different groups. Lower it to weaken this preference. |
| `crowded` | Penalty for each distinct parent group beyond the first. Three groups cost 30 points. Bows and swords count as one weapons group. |
| `already_there` | Bonus for contents already in the candidate chest. Half the required amount earns 5 out of 10 points. |
| `stability` | Points for each stack transfer saved compared with a fresh plan. Zero disables layout reuse. |

### Choosing neighbors

```ini
[affinity]
Metal = Ore 90, Currency 75
```

A pair works in both directions and replaces the default score. Subgroups
work too. All else equal, metal scores 90 next to ore and 75 next to currency.
With the defaults a reservation needs a score above 60 (`50 + 10`) and room
for the entire partner. In a shared chest the weakest pair usually matters.
For categories in `pair_categories` a strong pair helps if no other score
falls below `same_category`.

Use integers for numeric `[balance]` settings and `[affinity]` scores.
The parser clamps them to −1000 through 1000. Start with 0 to 100 for pairs.

### When chests are scarce

The sorter counts slots after merging stacks. A stack of 500 arrows takes
one slot, while five swords take five. The largest categories get the
largest chests. Among equal sizes, the sorter tries to keep items in place.

When categories outnumber chests, the sorter combines pairs in file order
until it has enough chests.

```ini
[category_pairs]
Equipment = Ammunition
Supplies = Animal care
Resources = Construction

[overflow]
Supplies = Plants, Animal parts, Seedlings, Alchemy
Equipment = Cloth, Leather, Metal, Gemstones
Resources = Workshops, Tools
```

If a pair is too large, the sorter looks for room for whole groups. In
`[overflow]`, put the receiving category on the left and the groups it can
take on the right, in order of preference. For example, cloth can join
equipment. The sorter tries to keep other leftovers in one mixed chest.
Sort again after adding or upgrading a chest to reclaim the space.

If a group cannot fit or chests outnumber categories, the regular group
and subgroup planner takes over. Add both sections to an older INI to
enable these rules. An empty or missing `[category_pairs]` section keeps
the regular planner.

### Remembering assignments

Saving requires `stability > 0` and either `assign = 1` or `rename_chests = 1`. Logging and snapshots may both be off.

After a successful sort, the mod saves group assignments under
`plugins/chest-sorter-layouts/`. On restart it matches deposit-enabled
chests by exact coordinates and capacity. Names, list order and temporary
IDs can change. Identical arrangements at identical coordinates share a
file even in different worlds.

After an upgrade, the sorter first looks for an exact match. If the file
does not exist yet, it tries the latest valid layout with the same positions
and settings. One or more chests may grow, but none may shrink. The sorter
keeps existing assignments where possible and can use the new space for
overflow from the same groups.

When you add empty, unnamed chests, the sorter can reuse the saved layout
if the rest of the base still matches. A missing match, damaged file or
different `chest-sorter.ini` contents trigger a fresh plan. Missing or duplicate positions limit reuse
to memory. To reset assignments, close the game and move only the `.layout` files
outside `plugins`.

With positive `stability`, the sorter also tries that layout with the current
contents. If a shared chest fills up, it tries moving the smallest group that
frees enough slots. If no whole group fits, only the incoming group can
overflow into a related chest or a spare one.
A trial must fit everything and save moves. A trial with no transfers wins
immediately. Otherwise, saved moves times `stability` must reach
`same_category`. Set `stability = 0` to always plan from scratch.

When space opens in a dedicated chest, the sorter brings back matching
stacks from mixed chests. For example, if the jewelry chest has two free
slots and four rings are stored with weapons, two rings move back. The
others stay with the weapons until more room opens up. Protected chests
never give up items.

### When a group gets its own chest

After top-ups and overflow, the sorter checks how many slots a group occupies
after merging stacks. When related groups fit together, these settings apply.

```ini
[balance]
split_percent = 25
merge_percent = 10
merge_stacks = 1
```

- `split_percent` sets the minimum share of the available chest required
  for a separate group. With 24 slots the default requires six stacks.
- `merge_percent` returns a dedicated group to related storage at or below
  this percentage. With 24 slots this means at most two stacks. At three
  to five stacks the previous arrangement stays in effect.
- `merge_stacks` also returns this many stacks or fewer regardless of the
  percentage. A single ore stack can rejoin metal even in an eight-slot
  chest where it occupies 12.5%. Set to zero to disable this rule.

The split percentage is clamped to 1–100 and the merge percentage to zero
through one less than the split percentage. Merging takes priority if both
thresholds apply. A group can still use a separate chest if shared storage
is full. Protected chests keep their usual rules.

## Names and translations

A name is taken from the first place that has one:

1. the column of your language in `chest-names.csv`,
2. the texts of the game, in the language you play in,
3. the `en` column,
4. the INI key if no suitable display name is available.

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
