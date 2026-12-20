"""Read and author Dreamcast multi-unit directories. Bank data stays opaque."""
import hashlib
import json
import struct

from programs import array, integer, keys

TAGS = ("SMPB", "SMDB", "SMSB", "SOSB", "SFPB", "SFOB", "SFPW", "SPSR")
ABSENT = 0xffffffff
LIMIT = 2 << 20


def require(condition, message):
    if not condition:
        raise ValueError(message)


def inspect(image):
    require(len(image) >= 32, "short multi-unit")
    tag, version, count = struct.unpack_from("<4sII", image)
    require(tag == b"SMLT" and version in (2, 0x101), "unsupported multi-unit")
    cursor = (count + 1) * 32
    require(0 < count <= 1024 and cursor <= len(image), "bad multi-unit directory")
    entries, spans, seen = [], [], set()
    for i in range(count):
        tag, number, address, size, offset, length, x, y = struct.unpack_from(
            "<4s7I", image, (i + 1) * 32)
        name = tag.decode("ascii")
        require(name in TAGS and (name, number) not in seen, "unknown or duplicate bank")
        seen.add((name, number))
        require((address | size) % 32 == 0 and address + size <= LIMIT,
                "invalid sound RAM reservation")
        if size:
            require(all(end <= address or start >= address + size for start, end in spans),
                    "overlapping sound RAM reservations")
            spans.append((address, address + size))
        row = dict(type=name, number=number, address=address, size=size)
        if x or y:
            row["reserved"] = [x, y]
        if (offset, length) != (ABSENT, ABSENT):
            require(offset == cursor and 0 < length <= size and not length % 32 and
                    offset + length <= len(image) and image[offset:offset+4] == tag,
                    "invalid merged bank")
            row["source"] = f"bank-{i:04d}.{name.lower()}"
            cursor += length
        entries.append(row)
    require(cursor == len(image), "unaccounted multi-unit bytes")
    return dict(version=version, reserved=image[12:32].hex(), banks=entries)


def unpack(source, dest):
    image = source.read_bytes()
    spec = inspect(image)
    cursor = (len(spec["banks"]) + 1) * 32
    for i, row in enumerate(spec["banks"]):
        if "source" in row:
            length, = struct.unpack_from("<I", image, (i + 1) * 32 + 20)
            (dest / row["source"]).write_bytes(image[cursor:cursor+length])
            cursor += length
    (dest / "map.json").write_text(json.dumps(spec, indent=2) + "\n")
    return report(spec, image)


def pack(spec, base, dest):
    keys(spec, ["version", "banks"], ["reserved"])
    banks = array(spec["banks"], 1024)
    padding = spec.get("reserved", "ff" * 20)
    require(isinstance(padding, str) and len(bytes.fromhex(padding)) == 20, "bad header")
    image = bytearray((len(banks) + 1) * 32)
    struct.pack_into("<4sII20s", image, 0, b"SMLT", integer(spec["version"]),
                     len(banks), bytes.fromhex(padding))
    for i, bank in enumerate(banks):
        keys(bank, ["type", "number", "address", "size"], ["reserved", "source"])
        require(bank["type"] in TAGS, "unknown bank type")
        offset = length = ABSENT
        if "source" in bank:
            require(isinstance(bank["source"], str), "expected bank path")
            with (base / bank["source"]).open("rb") as stream:
                data = stream.read(LIMIT + 1)
            offset, length = len(image), len(data)
            require(offset + length <= LIMIT + 32 * (len(banks) + 1), "oversized banks")
            image.extend(data)
        extra = array(bank.get("reserved", [0, 0]), 2, 2)
        struct.pack_into("<4s7I", image, (i+1)*32, bank["type"].encode("ascii"),
                         integer(bank["number"], 0, ABSENT), integer(bank["address"], 0, LIMIT),
                         integer(bank["size"], 0, LIMIT), offset, length,
                         *(integer(x, 0, ABSENT) for x in extra))
    checked = inspect(image)
    (dest / "banks.mlt").write_bytes(image)
    return report(checked, image)


def report(spec, image):
    return dict(version=spec["version"], banks=len(spec["banks"]),
                embedded=sum("source" in row for row in spec["banks"]),
                reserved_bytes=sum(row["size"] for row in spec["banks"]),
                sha256=hashlib.sha256(image).hexdigest())
