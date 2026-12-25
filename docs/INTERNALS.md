# How it works

Addresses are for game revision 1326332, image base `0x140000000`.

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

1. `dinput8.dll` is loaded by the game and forwards all calls to System32.
2. On load it searches the executable for the routine's prologue and for the
   comparison code with offsets `0xCC` and `0xCD`. Exactly one match is
   required, otherwise nothing is patched.
3. The first 14 bytes of the routine become a jump to the replacement. The
   original is replaced completely, so no trampoline is needed.
4. The replacement orders stacks by group, pattern, tier, name, id and amount.
   Stacks of one item always stay adjacent because the game merges neighbours.

If the rules are missing or sorting fails, the game's own order is used.

## After a game update

Run the tests against the new `enshrouded.exe`. They compare the untouched
routine with `sort_like_game` on 200 stacks, so they catch a changed layout or
order. If the routine is not found, look for the code that references the
string `[sortInventory] itemsToSort OOM`: the routine is called shortly after.
