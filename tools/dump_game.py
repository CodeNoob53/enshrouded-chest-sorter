"""Take item descriptions and texts out of an installed copy of Enshrouded, for
the test bench. Read-only. Never commit the result, it belongs to the game.

    python tools/dump_game.py "<game folder>" build/game-data

Writes items.bin (every keen::ItemInfo) and texts-<language>.bin for English (1)
and Ukrainian (34). Needs Python 3.14+ (compression.zstd).
"""

import struct
import sys
from compression import zstd
from pathlib import Path

from dump_items import ITEM_INFO_TYPE, RESOURCE_KEYS, RESOURCE_VALUES, ZSTD_MAGIC, unpack_resources

LANGUAGES = {1, 34}
LOCA_COLLECTION_TYPE = 0x3F13FF35  # the list of languages with the hash of their texts
CONTENT_HASHES = 0x48
CONTENT_PLACES = 0x50


def table(index: bytes, field: int) -> tuple[int, int]:
    offset, count = struct.unpack_from("<II", index, field)
    return field + offset, count


def read_content(game: Path, index: bytes, content_hash: bytes) -> bytes:
    """Contents lie in enshrouded_NNN.dat, their hash starts with the size."""
    hashes, count = table(index, CONTENT_HASHES)
    places, _ = table(index, CONTENT_PLACES)
    for i in range(count):
        if index[hashes + 16 * i : hashes + 16 * i + 16] == content_hash:
            break
    else:
        raise SystemExit("texts not found")
    offset, file_number = struct.unpack_from("<II", index, places + 16 * i)
    with open(game / f"enshrouded_{file_number >> 16:03d}.dat", "rb") as file:
        file.seek(offset)
        data = file.read(struct.unpack_from("<I", content_hash)[0])
    return zstd.decompress(data) if data.startswith(ZSTD_MAGIC) else data


def main() -> None:
    if len(sys.argv) != 3:
        raise SystemExit(__doc__)
    game, target = Path(sys.argv[1]), Path(sys.argv[2])
    target.mkdir(parents=True, exist_ok=True)
    index = (game / "enshrouded.kfc").read_bytes()
    if index[:4] != b"KFC4":
        raise SystemExit(f"unsupported index format {index[:4]!r}, expected KFC4")
    data = unpack_resources((game / "enshrouded.kfc_resources").read_bytes())
    keys, count = table(index, RESOURCE_KEYS)
    values, _ = table(index, RESOURCE_VALUES)

    items = []
    languages = {}
    for i in range(count):
        (type_hash,) = struct.unpack_from("<I", index, keys + 32 * i + 16)
        start, size = struct.unpack_from("<II", index, values + 8 * i)
        if type_hash == ITEM_INFO_TYPE:
            items.append(struct.pack("<I", size) + data[start : start + size])
        elif type_hash == LOCA_COLLECTION_TYPE:
            field = start + 0x20
            offset, entries = struct.unpack_from("<II", data, field)
            for entry in range(field + offset, field + offset + entries * 0x28, 0x28):
                languages[data[entry]] = data[entry + 8 : entry + 24]
    (target / "items.bin").write_bytes(struct.pack("<I", len(items)) + b"".join(items))
    for language in sorted(LANGUAGES & languages.keys()):
        (target / f"texts-{language}.bin").write_bytes(read_content(game, index, languages[language]))
    print(f"{len(items)} items, texts in {len(LANGUAGES & languages.keys())} languages")


if __name__ == "__main__":
    main()
