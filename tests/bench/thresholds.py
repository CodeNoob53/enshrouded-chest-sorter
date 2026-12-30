"""Counterfactual two-chest model only. No planner or INI changes."""
from collections import Counter
from itertools import product


def dedicated(was, stacks, capacity, other, start, stop, floor=0):
    """One related chest and one available chest, both of the same capacity."""
    if not stacks:
        return False
    if stacks + other > capacity:
        return True
    if was:
        return stacks > floor and stacks * 100 > capacity * stop
    return stacks * 100 >= capacity * start


def traces(cap):
    yield "ramp", list(range(1, cap + 1)) + list(range(cap - 1, 0, -1))
    yield "small", [1, 2, 1, 3, 2, 1] * 3
    for percent in (25, 50):
        at = (cap * percent + 99) // 100
        yield f"pulse{percent}", [at - 1, at, at + 1, at, at - 1] * 4


def compare(start, stop, floor=0):
    stats = Counter()
    for cap, occupied in product((8, 16, 24, 32, 40), (25, 50, 75, 100)):
        other = cap * occupied // 100
        for _, sequence in traces(cap):
            was = False
            previous = 0
            stats["traces"] += 1
            for stacks in sequence:
                now = dedicated(was, stacks, cap, other, start, stop, floor)
                assert now or stacks + other <= cap
                stats["steps"] += 1
                stats["reserved"] += now
                stats["forced"] += stacks + other > cap
                stats["single"] += now and stacks == 1 and other < cap
                if now != was:
                    stats["changes"] += 1
                    # Only pre-existing stacks switch homes. New loot can
                    # be deposited directly, withdrawn stacks no longer exist.
                    stats["relocated"] += min(previous, stacks)
                was, previous = now, stacks
    return stats


if __name__ == "__main__":
    for split, join, floor in ((0, 0, 0), (25, 10, 0), (25, 10, 1), (50, 25, 0), (100, 99, 0)):
        print(f"{split}/{join} floor={floor}", dict(compare(split, join, floor)))
