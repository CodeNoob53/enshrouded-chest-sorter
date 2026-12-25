"""List the items of an installed copy of Enshrouded as CSV: item_id,category,name.

Read-only. The names are the ones used by the patterns in chest-sorter.ini.
Needs Python 3.14+ (compression.zstd).

    python tools/dump_items.py "<game folder>" items.csv
"""

import csv
import struct
import sys
from compression import zstd
from pathlib import Path

ITEM_INFO_TYPE = 0xB5CE8765  # keen::ItemInfo
CATEGORY = 0xCC
DEBUG_NAME = 0x820
RESOURCE_KEYS = 0x60  # header fields: relative offset, count
RESOURCE_VALUES = 0x68
ZSTD_MAGIC = b"\x28\xb5\x2f\xfd"


def unpack_resources(packed: bytes) -> bytes:
    """Join the zstd frames, which are separated by alignment padding."""
    chunks = []
    position = 0
    while position >= 0:
        frame = zstd.ZstdDecompressor()
        chunks.append(frame.decompress(packed[position:]))
        end = len(packed) - len(frame.unused_data)
        position = packed.find(ZSTD_MAGIC, end)
    return b"".join(chunks)


def read_items(game: Path):
    index = (game / "enshrouded.kfc").read_bytes()
    if index[:4] != b"KFC4":
        raise SystemExit(f"unsupported index format {index[:4]!r}, expected KFC4")
    data = unpack_resources((game / "enshrouded.kfc_resources").read_bytes())

    keys_offset, count = struct.unpack_from("<II", index, RESOURCE_KEYS)
    values_offset, _ = struct.unpack_from("<II", index, RESOURCE_VALUES)
    keys = RESOURCE_KEYS + keys_offset
    values = RESOURCE_VALUES + values_offset
    for i in range(count):
        (type_hash,) = struct.unpack_from("<I", index, keys + 32 * i + 16)
        if type_hash != ITEM_INFO_TYPE:
            continue
        (start,) = struct.unpack_from("<I", index, values + 8 * i)
        (item_id,) = struct.unpack_from("<I", data, start)
        field = start + DEBUG_NAME
        offset, length = struct.unpack_from("<II", data, field)
        name = data[field + offset : field + offset + length].decode("utf-8")
        yield item_id, data[start + CATEGORY], name


def main() -> None:
    if len(sys.argv) != 3:
        raise SystemExit(__doc__)
    items = sorted(read_items(Path(sys.argv[1])), key=lambda item: (item[1], item[2]))
    with open(sys.argv[2], "w", encoding="utf-8", newline="") as file:
        writer = csv.writer(file, lineterminator="\n")
        writer.writerow(["item_id", "category", "name"])
        writer.writerows(items)
    print(f"{len(items)} items")


if __name__ == "__main__":
    main()
