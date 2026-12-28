# Internals

[Back to the readme](../README.md)

How the game sorts and where the mod steps in.

- [The game](#the-game)
- [The mod](#the-mod)
- [Magic chests of a base](#magic-chests-of-a-base)
- [Moving items](#moving-items)
- [Texts of the game](#texts-of-the-game)
- [Source files](#source-files)
- [After a game update](#after-a-game-update)

> [!NOTE]
> Addresses are for game revision 1326332, image base `0x140000000`. The mod does
> not use them: it finds every function by its code.

```mermaid
flowchart LR
    press([Sort is pressed]) --> game[sortInventory of the game]
    game --> magic{Magic chest of a base?}
    magic -- no --> done([Done])
    magic -- yes --> read[Mod: read all magic chests]
    read --> tidy[Group stacks in eligible chests]
    tidy --> fill[Fill player chests] --> plan[Plan remaining items]
    plan --> move[Game transactions] --> check[Verify counts and slots]
```

## The game

`sortInventory` (`0x1404034F0`) handles `SortInventoryAction`. It takes every
stack out of the inventory into an array, sorts the array, merges neighbouring
stacks of the same item and puts everything back.

The array is sorted by a separate routine at `0x140401670`, called only from
there (and from itself):

```cpp
struct ItemStack {          // 24 bytes
    uint32_t item_id;
    uint32_t instance_id;   // 0 for ordinary stackable items
    uint32_t amount;
    uint32_t padding;
    const ItemInfo* info;
};
void sort(ItemStack* begin, ItemStack* end, bool);
```

| Key | Field            | Offset in `keen::ItemInfo` |
| --- | ---------------- | -------------------------- |
| 1   | `category`       | `0xCC`                     |
| 2   | `ammunitionType` | `0xCD`                     |
| 3   | `rarity`         | `0x17`                     |
| 4   | `itemId`         | `0x00`                     |
| 5   | amount, largest first | in the stack          |

`ItemInfo::debugName` (`0x820`) is a `BlobString`: a 32-bit offset relative to
the field, then a 32-bit length. It holds names like `Material_T4_Iron_Bar`.

## The mod

1. The mod is an ASI plugin. Ultimate ASI Loader (`dinput8.dll`) loads it and
   calls `InitializeASI` before the code of the game starts.
2. There it searches the executable for the routine's prologue and for the
   comparison code with offsets `0xCC` and `0xCD`. Exactly one match is
   required, otherwise nothing is patched.
3. The first 14 bytes of the routine become a jump to the replacement. The
   original is replaced completely, so no trampoline is needed.
4. The first sort uses the game order. Only follow-up calls for confirmed
   magic chests group stacks by group, subgroup, pattern, tier, name, id and amount.
   Within each group and subgroup, items sharing a name GUID form a block
   at the first variant's position. The sorter compares rarity first, then
   level, both descending. Exact ties retain the previous order, keeping
   mergeable stacks adjacent. Missing GUIDs use exact internal names.

The sorter copies rarity and level from the 20-byte `keen::ecs::ItemState`
component of each item entity (offsets `0x10` and `0x11`). It verifies the
inventory, slot, item ID and rarity range. Level zero is valid only if
both bounds of `ItemInfo.itemLevelRange` at `0x678` are zero. Missing
instance data falls back to catalog rarity and a fixed level if known.

After transfers, the sorter checks actual slot order and retries only
out-of-order chests once, without repeating transfers. In `dev` builds
with `log_plan`, the final report shows slots, levels and rarities (0–4)
for duplicate IDs and flags missing instance data with a question mark.

If the rules are missing or sorting fails, the game's own order is used.

## Magic chests of a base

The mod makes its plan after the game has finished `sortInventory`. Up to here it
only reads memory and calls lookups that change nothing.

1. The only `call sortInventory` (`0x14040A681`) goes to the mod through a jump
   placed in the dead code of the replaced sort routine. `sortInventory` itself
   is not modified.
2. Its second argument holds the parameters of the system `inventory_actions`,
   which runs on the server side of the game:

| Offset  | Parameter                                                |
| ------- | -------------------------------------------------------- |
| `0x010` | player input, the target inventory is at `+0x74`          |
| `0x0B0` | `BasicPlayerInfos`                                       |
| `0x0C8` | `PlayerBasesSystemServer`                                |
| `0x0D8` | `ItemRegistry`                                           |
| `0x100` | `InventoryCraftingStock`: accepts deposits by default    |
| `0x110` | `CurrentTransform`: position, 32.32 fixed point          |
| `0x130` | `CustomPlayerString`: id of the chest name               |
| `0x148` | `Inventory`: 8 stacks                                    |
| `0x150` | `DynamicInventoryCraftingStock`: the choice of the player |
| `0x160` | `InventorySetup`: up to 16 linked inventories            |
| `0x168` | `ItemState`: slot, item ID, rarity and level             |

3. Lookups: base inventories `0x140475DC0`, entity `0x1409B93F0`, component
   `0x1409C6270`, shared component `0x1409C69D0`, current player `0x1409C6710`,
   item info `0x140EB53C0`, player string `0x140EAFC20`.
4. The table of player strings is not a parameter. `BasicPlayerInfos` is
   embedded in the server state at `+0x498`, and the state points to the table
   at `+0x58`. The mod uses it only if the state also points to the known
   `PlayerBasesSystemServer` (`+0x2B0`) and `ItemRegistry` (`+0x1D8`).

Every function is found by signature, and all of them must match, otherwise the
log is off. Reads are guarded, so a wrong pointer ends in a message in the log.

### Named chests

With `rename_chests = 0` a player-labeled chest is a destination only. It can
receive more of item IDs already present, regardless of the label text.
The planner simulates those deposits first, then assigns the remaining
items among unnamed and mod-labeled chests if `assign` is enabled. With `rename_chests = 1`
all eligible chests go straight to automatic assignment and relabeling.

After a confirmed rename, the plugin stores a `.name` record for the unique
position, capacity and exact label, independent of layout stability. A zero-length
label records a confirmed automatic clear. The separate `revoked` marker
never matches a label, even an empty one. A readable
change or deletion invalidates that record. Missing or ambiguous matches
default to player ownership for nonempty labels.
## Moving items

Priority deposits record the remaining quantity before each split. The game
takes a whole source slot once per transaction. The transaction writes any
unallocated quantity back to the same slot, then fills destinations. When
a batch ends mid-stack, the next batch validates the remaining count again.

Items are moved by the inventory transactions of the game: construct, begin, take,
put, then commit or discard, and destroy. All of them are found by signature. If one
is missing, moving is off and the plan is still written.

1. Chests with several incomplete stacks of one item, or not in the order of the rules,
   are sorted first by the game itself: `sortInventory` gets a copy of its parameters with another target.
2. All stacks of a part of the plan are taken, then put, so two full chests can swap.
   If one step fails, the whole transaction is discarded.
3. A transaction holds 500 steps. A longer plan is divided into parts. The moves are
   ordered so that each finds a free slot, and a ring of full chests stays in one part.
4. After every transaction all chests are read again and compared with what they
   should hold, slot by slot. Any difference switches moving off until the next start.
5. The changed chests are sorted by the game, and every chest is counted once more.

Weapons and other items with a state of their own keep it: the commit of the game
updates where they are.

## Naming chests

The name of a chest is the component `CustomPlayerString`: the id of a text in
`CustomPlayerStringsSystem`. The id is the FNV-1a hash (64 bits) of the text, and the
table counts how many entities use each text. It has room for 1024 texts of up to 256
bytes in UTF-8.

When a player types a name, the server gets a `CustomPlayerStringClientMessage` with the
entity and the text. Its handler is `0x140E825A0`, called once per tick:

1. `0x1409B9D20` finds the component of the entity.
2. `0x140E8FA80` lets go of the old text, adds the new one and returns its id. An
   empty text has the id 0.
3. The id is written into the component. An entity without one gets it from
   `0x140967600`.

The sort handler queues names for the server's player message handler. That handler
gets the server object, which owns the state at `+0x1D8`, the world at `+0x1D0`
and the table at `+0x58`. After a transfer the mod skips one invocation before
applying names. A change to the current text ID since planning cancels the queued
rename for that chest. An unreadable name is not an invitation to overwrite it.

### Checking persistence

A lookup in the live string table cannot verify a world save. In affected saves
the table contained the new text while the chest still referenced the old ID,
no longer present in the table. This occurred on chests involved in transfers.
Delaying the write tests whether separating the two changes helps. The exact
point at which the game serializes a chest has not been confirmed.

With Python and `zstandard` installed, use
`python tools/check_saved_names.py <world.ksd> [backup ...]` on local files
after the game finishes saving. This read-only tool recognizes the observed
SV2C v2 table and a specific chest record pattern inside Zstandard frames.
It prints no text. Exit 1 indicates references missing from the table and
2 means the format or data could not be checked. Empty records can be
intentional. A clean report cannot prove that every name is the expected one.

For an in-game test, log a transfer that changes an existing name. Verify the
new name before quitting, then compare the save and the first read after
restart by position. Repeat with an autosave and with a quick normal exit.
Keep logs private since they include chest coordinates and names.

The full message handler is found by signature, and the other functions are taken from
its calls. If anything differs, renaming is off and the rest works. The mod stops at 1000
texts, because a full table lets go of the old text before it refuses the new one. Every
name is read back; if one is not kept, renaming is off until the next start.

## Texts of the game

The game keeps its texts in a `LocaPool`, created once at `0x141245420`. The mod
redirects the only call (`0x14085970D`) to remember the pool. `0x141245FE0`
finds a text by id: in the current language (`+0xE0`), then in English (`+0x90`),
then in the drafts of the developers (`+0x40`). `0x141245B60` looks similar but
reads only the drafts. The language (`keen::LanguageId`) is at `+0xD8`.

An id is the FNV-1a hash of the GUID of the text, so it does not depend on the
game version. The ids in `chest-names.csv` mostly belong to categories of the
crafting menu and to item names.

## Source files

| File | What it does |
| --- | --- |
| `plugin.cpp` | entry point, log, hooks |
| `rules.*`, `ini.h` | groups, subgroups, categories |
| `sorter.*` | order of stacks inside a chest |
| `hook.*`, `scan.*` | finds and redirects functions of the game |
| `base_chests.*` | reads the magic chests of a base |
| `game_text.*`, `chest_names.*` | names of chests |
| `balance.*`, `plan.*`, `base_plan.*` | who shares a chest, what goes where |
| `transfer.*` | moves the items and checks the result |
| `rename.*` | gives names to the chests |
| `report.*` | the plan as text for the log |

## After a game update

Run the tests against the new `enshrouded.exe`. They compare the untouched
routine with `sort_like_game` on 200 stacks, so they catch a changed layout or
order. If the routine is not found, look for the code that references the
string `[sortInventory] itemsToSort OOM`: the routine is called shortly after.
