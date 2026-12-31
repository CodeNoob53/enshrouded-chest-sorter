"""Run the real transfer simulator. Only temporary files and the requested CSV are written."""
import argparse
import csv
import itertools
from pathlib import Path
import subprocess
import tempfile

PROFILES = {
    "ore": {"Ore": 1},
    "weapons": {"Weapons": 1},
    "resources": {"Ore": 4, "Metal": 3, "Wood": 2, "Cloth": 1},
    "dominant": {"Weapons": 15, "Tools": 1, "Arrows": 1, "Potions": 1},
    "mixed": dict.fromkeys(("Weapons", "Tools", "Spells", "Arrows", "Raw food", "Potions",
                             "Animal husbandry", "Wood", "Metal", "Building", "Furniture"), 1),
}


def allocate(profile, total):
    # Largest remainders avoid rounding a full test base over capacity.
    weights = PROFILES[profile]
    left = total - len(weights)
    if left < 0:
        raise ValueError("Not enough stacks to represent the profile")
    size = sum(weights.values())
    counts = {k: 1 + left * w // size for k, w in weights.items()}
    order = sorted(weights, key=lambda k: left * weights[k] % size, reverse=True)
    for k in order[:total - sum(counts.values())]:
        counts[k] += 1
    return counts


def matrix():
    for n, shape, fill, profile in itertools.product(
            (2, 3, 5, 9, 16), ("small", "standard", "mixed"),
            ("light", "half", "last", "full"), PROFILES):
        sizes = {"small": [8], "standard": [24], "mixed": [8, 40, 24]}[shape]
        slots = [sizes[i % len(sizes)] for i in range(n)]
        cap = sum(slots)
        total = {"light": max(11, cap // 5), "half": max(12, cap // 2),
                 "last": cap - 1, "full": cap}[fill]
        yield f"{n}-{shape}-{fill}-{profile}", slots, allocate(profile, total)
    for size in (8, 16, 24, 32, 40):
        for offset in (-1, 0, 1):
            yield f"edge-{size}-{offset:+}", [size] * 3, {"Weapons": size + offset, "Ore": 1}


def run(bench, exe, data, config, output, settle=False, case=None, strict=False):
    seen = set()
    failures = []
    cases = [row for row in matrix() if not case or row[0] in case]
    if case and set(case) != {row[0] for row in cases}:
        raise ValueError("Unknown test case")
    extra = ["--settle"] if settle else []
    with tempfile.TemporaryDirectory() as tmp, output.open("w", newline="", encoding="utf-8") as out:
        path = Path(tmp) / "qa.ini"
        writer = None
        for start in range(0, len(cases), 15):
            batch = cases[start:start + 15]
            text = []
            for title, slots, counts in batch:
                text += [f"[{title}]", "exact = 1", "chests = " + ", ".join(f"1x{s}" for s in slots)]
                text += [f"{g} = {amount}" for g, amount in counts.items()]
            path.write_text("\n".join(text) + "\n", encoding="utf-8")
            result = subprocess.run([bench, exe, data, config, path, "--details", *extra],
                                    stdout=subprocess.PIPE, encoding="utf-8")
            if result.returncode:
                raise RuntimeError(result.stdout)
            for line in result.stdout.splitlines():
                if not line.startswith("QA\t"):
                    continue
                _, case, variant, *values = line.split("\t")
                row = dict(case=case, variant=int(variant))
                row.update({key: int(value) for key, value in (pair.split("=") for pair in values)})
                if writer is None:
                    writer = csv.DictWriter(out, fieldnames=row.keys())
                    writer.writeheader()
                writer.writerow(row)
                if row.get("period") or row.get("press11") or (not settle and (row["press1"] or row["press2"] or row["press4"])):
                    failures.append((case, variant))
                if (case, int(variant)) in seen:
                    raise RuntimeError("Duplicate variant")
                seen.add((case, int(variant)))
            out.flush()
    if seen != set(itertools.product((title for title, _, _ in cases), range(10))):
        raise RuntimeError("Missing or unexpected variant")
    print(f"{len(seen)} variants, {len(failures)} unstable, results in {output}")
    if strict and failures:
        raise SystemExit(f"Unstable, first five cases: {failures[:5]}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("bench", "exe", "data", "config", "output"):
        parser.add_argument(key, type=Path)
    parser.add_argument("--settle", action="store_true", help="up to 12 sorts, no deposit")
    parser.add_argument("--strict", action="store_true", help="fail on repeat moves or unsettled layouts in settle mode")
    parser.add_argument("--case", action="append", help="one scenario ID, repeat for more")
    run(**vars(parser.parse_args()))
