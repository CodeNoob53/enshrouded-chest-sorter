"""Read-only diagnostic for the observed SV2C v2 world layout, not a save editor.

Usage: python tools/check_saved_names.py world0.ksd [backup ...]
Requires the zstandard package. Prints counts and unresolved IDs, never names.
"""
import argparse
from pathlib import Path
import re
import struct

TABLE = bytes.fromhex("5332424802000000040002000000")
FRAME = bytes.fromhex("28b52ffd")
# Observed chest record prefix. Bit 3 indicates the optional string ID.
CHEST = re.compile(rb"\x20\x01\x00([\x01\x09\x11\x19])\x51\x77\x14\xf1")
LIMIT = 64 << 20


def text_id(value):
    result = 14695981039346656037
    for byte in value:
        result = (result ^ byte) * 1099511628211 & 0xffffffffffffffff
    return result


def text_ids(data):
    if not data.startswith(b"SV2C\x02\x00") or data.count(TABLE) != 1:
        raise ValueError("unknown save or text table format")
    offset = data.index(TABLE) + len(TABLE)
    count, = struct.unpack_from("<I", data, offset)
    if count > 1024:
        raise ValueError("unsupported text count")
    offset += 4
    ids = set()
    for _ in range(count):
        key, length = struct.unpack_from("<QI", data, offset)
        offset += 12
        if length > 256 or offset + length > len(data) or key != text_id(data[offset:offset + length]):
            raise ValueError("invalid text table")
        ids.add(key)
        offset += length
    return ids


def references(block):
    for record in CHEST.finditer(block):
        if record[1][0] & 8:
            yield struct.unpack_from("<Q", block, record.end())[0]
        else:
            yield 0


def audit(path):
    import zstandard as zstd

    data = path.read_bytes()
    ids = text_ids(data)
    refs = []
    decoder = zstd.ZstdDecompressor(max_window_size=LIMIT >> 10)
    view = memoryview(data)
    for frame in re.finditer(re.escape(FRAME), data):
        try:
            chunk = view[frame.start():]
            if zstd.frame_content_size(chunk) > LIMIT:
                raise ValueError("oversized frame")
            block = decoder.decompress(chunk, max_output_size=LIMIT)
        except zstd.ZstdError as exc:
            raise ValueError("unsupported or incomplete frame") from exc
        refs.extend(references(block))
    if not refs:
        raise ValueError("no recognized chest records")
    missing = [key for key in refs if key and key not in ids]
    print(f"{path.name}: records={len(refs)} empty={refs.count(0)} unresolved={len(missing)}")
    for key in missing:
        print(f"  missing text ID {key}")
    return bool(missing)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("files", nargs="+", type=Path)
    status = 0
    for path in parser.parse_args().files:
        try:
            status = max(status, int(audit(path)))
        except (OSError, ImportError, ValueError, struct.error) as exc:
            print(f"{path.name}: inconclusive ({exc})")
            status = 2
    return status


if __name__ == "__main__":
    raise SystemExit(main())
