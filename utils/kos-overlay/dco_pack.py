#!/usr/bin/env python3
"""Build/verify fixed-linked DCo@ packages with optional startup tables.

This is build-time admission for trusted code, not an instruction verifier,
runtime loader, signature scheme or proof of application ABI compatibility.
"""
import argparse
import hashlib
import json
from pathlib import Path
import struct

from elf_plan import ELF_HEADER, integer, load_plan, power_of_two, require

HEADER = struct.Struct("<4s2sH10I16s")
DESCRIPTOR = struct.Struct("<6I8s")
SECTION = struct.Struct("<10I")
SYMBOL = struct.Struct("<IIIBBH")
MAX_SLOT = 0x100000
MAX_SEGMENTS = 16
INT32_MAX = 0x7fffffff
PROFILE_P1 = 1
PROFILE_VM = 2


def cstring(table, offset):
    require(0 <= offset < len(table), "string offset outside table")
    end = table.find(b"\0", offset)
    require(end >= 0, "unterminated ELF string")
    try:
        return table[offset:end].decode("ascii")
    except UnicodeDecodeError as error:
        raise ValueError("non-ASCII ELF name in static-C profile") from error


def slot_granule(base, size, profile):
    require(profile in (PROFILE_P1, PROFILE_VM), "unsupported ABI profile")
    low, high, granule = ((0x8c000000, 0x8e000000, 32) if profile == PROFILE_P1
                          else (0x1000, 0x7c000000, 4096))
    require(low <= base < high and 0 < size <= MAX_SLOT and size <= high - base,
            "expected bounded slot in selected profile's address range")
    require(base % granule == size % granule == 0, "slot base and size must be page aligned")
    return granule


def static_c_plan(image, base, size, profile=PROFILE_P1, imports=None):
    """Narrow unstripped GNU SH4 ELF profile; no runtime import/relocation action."""
    granule = slot_granule(base, size, profile)
    # Profile 1 coverage is not MMU protection. Profile 2 uses VM's 4 KiB plan.
    plan = load_plan(image, base, size, granule)
    require(plan["elf_flags"] == 9 and plan["elf_osabi"] == 0 and
            plan["elf_abi_version"] == 0, "expected plain GNU SH4 ELF flags/ABI")
    require(len(plan["segments"]) <= MAX_SEGMENTS, "too many load segments")
    require(all(s["elf_permissions"] in (4, 5, 6) for s in plan["segments"]),
            "expected readable non-WX load segments")
    fields = ELF_HEADER.unpack_from(image)
    shoff, entsize, count, names_index = fields[6], fields[11], fields[12], fields[13]
    require(entsize == SECTION.size and 1 < count < 0xff00 and
            0 < names_index < count, "missing/extended section metadata")
    require(shoff >= ELF_HEADER.size and shoff + count * entsize <= len(image),
            "truncated section table")
    sections = [SECTION.unpack_from(image, shoff + i * entsize) for i in range(count)]
    require(sections[0] == (0,) * 10, "invalid null section")

    def data(section):
        offset, length = section[4:6]
        require(offset <= len(image) and length <= len(image) - offset,
                "section outside file")
        return image[offset:offset + length]

    require(sections[names_index][1:3] == (3, 0), "invalid section name table")
    names = data(sections[names_index])
    require(names.startswith(b"\0"), "invalid section names")
    tables, exports, functions = {}, {}, set()
    imports = {} if imports is None else imports
    require(isinstance(imports, dict), "invalid static imports")
    symtabs, allocated = [], []
    for i, s in enumerate(sections[1:], 1):
        name = cstring(names, s[0])
        kind, flags, addr, offset, length, link, info, align, stride = s[1:]
        require(align in (0, 1) or power_of_two(align), "invalid section alignment")
        if kind != 8:
            data(s)
        if name in (".debug_str", ".debug_line_str") and kind == 1 and flags == 0x30:
            require(addr == 0 and stride == 1, "invalid DWARF strings")
            continue
        require(flags & ~7 == 0, "unsupported section flags (including TLS)")
        if flags & 2:
            families = ((".text", 1, 6), (".rodata", 1, 2),
                        (".data", 1, 3), (".bss", 8, 3))
            if name in (".ovl_init", ".ovl_fini"):
                require(name not in tables and kind == 1 and flags == 3 and
                        length and not (addr | length) & 3, "invalid lifecycle table")
                tables[name] = s
            else:
                require(any((name == n or name.startswith(n + ".")) and
                            kind == k and flags == f for n, k, f in families),
                        "unsupported allocated section: " + name)
            require(link == 0 and info == 0 and stride == 0,
                    "unsupported allocated-section metadata")
            require(not length or align <= 1 or addr % align == 0,
                    "misaligned allocated section")
            if length:
                relative = addr - base
                owners = [p for p in plan["segments"] if
                          p["memory_offset"] <= relative and
                          relative + length <= p["memory_offset"] + p["memory_size"]]
                require(len(owners) == 1, "section not covered by one load segment")
                p = owners[0]
                require(not flags & 1 or p["elf_permissions"] & 2,
                        "writable section in non-writable segment")
                require(not flags & 4 or p["elf_permissions"] & 1,
                        "code section in non-executable segment")
                if kind == 8:
                    require(relative >= p["zero_offset"], "BSS overlaps file-backed data")
                else:
                    delta = relative - p["memory_offset"]
                    require(delta + length <= p["file_size"] and
                            offset == p["file_offset"] + delta,
                            "section/file mapping disagrees with load segment")
                allocated.append((addr, addr + length))
        else:
            require(flags == 0, "non-allocated section has active flags")
            require((kind == 2 and name == ".symtab") or
                    (kind == 3 and name in (".strtab", ".shstrtab")) or
                    (kind == 1 and (name == ".comment" or name.startswith(".debug"))),
                    "unsupported metadata/relocation section: " + name)
            if kind == 2:
                symtabs.append(s)
    ordered = sorted(allocated)
    require(all(a[1] <= b[0] for a, b in zip(ordered, ordered[1:])),
            "overlapping allocated sections")
    require(len(symtabs) == 1, "one complete symbol table required (do not strip)")
    table = symtabs[0]
    require(table[9] == SYMBOL.size and table[5] % SYMBOL.size == 0 and
            0 < table[6] < count and sections[table[6]][1:3] == (3, 0),
            "invalid symbol table")
    strings = data(sections[table[6]])
    require(strings.startswith(b"\0"), "invalid symbol string table")
    symbols = data(table)
    require(len(symbols) >= SYMBOL.size and symbols[:SYMBOL.size] == bytes(SYMBOL.size),
            "invalid null symbol")
    symbol_count = len(symbols) // SYMBOL.size
    require(0 < table[7] <= symbol_count, "invalid local-symbol boundary")
    entry_found = False
    for i in range(1, symbol_count):
        name_at, value, length, info, other, index = SYMBOL.unpack_from(symbols, i * SYMBOL.size)
        name = cstring(strings, name_at)
        binding, kind = info >> 4, info & 15
        require(binding in (0, 1) and kind in (0, 1, 2, 3, 4) and other == 0,
                "unsupported weak/TLS/other symbol")
        require((i < table[7]) == (binding == 0), "invalid symbol binding order")
        require(index != 0, "unresolved symbol: " + name)
        if kind == 4:
            require(binding == 0 and index == 0xfff1 and value == 0 and length == 0,
                    "invalid file symbol")
            continue
        if index == 0xfff1:
            resident = (binding == 1 and name in imports and imports[name] == value and
                        0x8c000000 <= value < 0x8e000000 and not base <= value < base + size)
            require(kind == 0 and length == 0 and
                    ((name == "SLOT_BASE" and value == base) or resident),
                    "unsupported absolute symbol: " + name)
            continue
        require(0 < index < count, "unsupported common/extended symbol index")
        owner = sections[index]
        if kind == 3 and binding == 0 and not owner[2] & 2:
            require(not name and not value and not length, "invalid metadata section symbol")
            continue
        require(binding == 0 or name not in imports, "member defines resident import: " + name)
        require(owner[2] & 2 and owner[3] <= value <= owner[3] + owner[5] and
                length <= owner[3] + owner[5] - value, "symbol outside allocated section")
        if kind == 2:
            require(owner[2] & 4 and value % 2 == 0, "function outside aligned code")
            if length >= 2:
                functions.add(value)
        if binding == 1 and kind in (1, 2) and length:
            require(name not in exports, "duplicate exported symbol")
            exports[name] = value - base
        if name == "_overlay_entry":
            require(binding == 1 and kind == 2 and value == base + plan["entry_offset"] and
                    length >= 2 and not entry_found, "invalid overlay entry symbol")
            entry_found = True
    require(entry_found, "missing typed _overlay_entry")
    plan["exports"] = exports
    plan["lifecycle"] = []
    for name in (".ovl_init", ".ovl_fini"):
        table = tables.get(name)
        if table:
            for (address,) in struct.iter_unpack("<I", data(table)):
                require(address in functions, "lifecycle target outside typed code")
            plan["lifecycle"].extend((table[3] - base, table[5] // 4))
        else:
            plan["lifecycle"].extend((0, 0))
    return plan


def encode_segments(segments):
    return b"".join(DESCRIPTOR.pack(s["memory_offset"], s["file_size"], s["memory_size"],
                                    s["file_offset"], s["elf_permissions"], s["alignment"],
                                    bytes(8)) for s in segments)


def validate_package(package):
    """Check serialized loader inputs, including images embedded in resource banks."""
    require(HEADER.size <= len(package) <= INT32_MAX, "invalid package size")
    h = HEADER.unpack_from(package)
    magic, layout, width, _member_id, count, base, size, entry, profile, start, length, total, stride, hooks = h
    require(magic == b"DCo@" and layout in (b"EL", b"PK") and width == HEADER.size and
            1 <= count <= MAX_SEGMENTS and stride == DESCRIPTOR.size and
            start == width + count * stride and start + length == total == len(package) and
            length >= (2 if layout == b"PK" else ELF_HEADER.size), "invalid package header")
    page = slot_granule(base, size, profile)
    if layout == b"EL":
        plan = load_plan(package[start:], base, size, page)
        require(plan["entry_offset"] == entry and plan["elf_flags"] == 9 and
                plan["elf_osabi"] == plan["elf_abi_version"] == 0 and
                package[width:start] == encode_segments(plan["segments"]),
                "package descriptors or entry disagree with ELF")
    end = packed = last_flags = 0
    code, writable = [], []
    for pos in range(width, start, stride):
        dest, stored, extent, src, perms, align, reserved = DESCRIPTOR.unpack_from(package, pos)
        require(reserved == bytes(8) and perms in (4, 5, 6) and
                extent and stored <= extent and end <= dest and dest + extent <= size and
                src + stored <= length, "invalid segment descriptor")
        require(dest // page * page >= end or perms == last_flags, "conflicting page permissions")
        if layout == b"PK":
            require(align == 1 and src == packed, "invalid compact segment")
            packed += stored
        if perms == 5:
            code.append((dest, dest + stored))
        if perms == 6:
            writable.append((dest, dest + stored, start + src))
        end, last_flags = dest + extent, perms
    require(layout != b"PK" or packed == length, "unused compact payload")

    def executable(offset):
        return offset % 2 == 0 and any(lo <= offset and offset + 2 <= hi for lo, hi in code)

    require(executable(entry), "entry outside initialized code")
    tables = []
    for offset, n in struct.iter_unpack("<II", hooks):
        if not n:
            require(not offset, "offset for absent hook table")
            continue
        limit = offset + 4 * n
        require(offset % 4 == 0 and all(limit <= lo or hi <= offset for lo, hi in tables),
                "unaligned or overlapping hook tables")
        tables.append((offset, limit))
        where = next((src + offset - lo for lo, hi, src in writable
                      if lo <= offset and limit <= hi), None)
        require(where is not None, "hook table outside initialized writable data")
        for pos in range(where, where + 4 * n, 4):
            require(executable(struct.unpack_from("<I", package, pos)[0] - base),
                    "hook target outside initialized code")
    return h


def pack(image, base, size, profile=PROFILE_P1, imports=None, *, compact=False, member_id=0):
    plan = static_c_plan(image, base, size, profile, imports)
    segments = plan["segments"]
    elf_offset = HEADER.size + len(segments) * DESCRIPTOR.size
    payload = image
    if compact:
        payload = bytearray()
        for segment in segments:
            start = segment["file_offset"]
            segment["file_offset"] = len(payload)
            # The target scatters bytes. Original PT_LOAD congruence is
            # checked against the retained ELF before packing.
            segment["alignment"] = 1
            payload.extend(image[start:start + segment["file_size"]])
    total = elf_offset + len(payload)
    require(total <= INT32_MAX, "package exceeds supported source length")
    layout = "PK" if compact else "EL"
    require(type(member_id) is int and 0 <= member_id <= 0xffffffff, "bad member ID")
    header = HEADER.pack(b"DCo@", layout.encode(), HEADER.size, member_id, len(segments), base, size,
                         plan["entry_offset"], profile, elf_offset, len(payload), total,
                         DESCRIPTOR.size, struct.pack("<4I", *plan["lifecycle"]))
    descriptors = encode_segments(segments)
    package = header + descriptors + bytes(payload)
    validate_package(package)
    manifest = {"schema": "kos-overlay-package", "layout": layout,
                "member_id": member_id, "package_bytes": total, "package_sha256": hashlib.sha256(package).hexdigest(),
                "elf_bytes": len(image), "elf_sha256": plan["image_sha256"],
                "execution_base": base, "slot_bytes": size,
                "entry_offset": plan["entry_offset"], "abi_profile": profile}
    if imports:
        manifest["imports"] = imports
    return package, manifest


def verify(package, expected, original=None):
    require(expected.get("schema") == "kos-overlay-package" and expected.get("layout") in ("EL", "PK"),
            "unsupported expected manifest")
    require(len(package) >= HEADER.size and len(package) == expected.get("package_bytes") and
            hashlib.sha256(package).hexdigest() == expected.get("package_sha256"),
            "package length/digest mismatch")
    h = validate_package(package)
    require(h[1] == expected["layout"].encode() and h[8] == expected.get("abi_profile"),
            "unexpected layout or profile")
    compact = h[1] == b"PK"
    require(not compact or original is not None, "compact verification requires the original ELF")
    rebuilt, manifest = pack(original if compact else package[h[9]:], h[5], h[6], h[8],
                             expected.get("imports"), compact=compact, member_id=expected.get("member_id"))
    require(rebuilt == package, "package metadata disagrees with admitted ELF")
    require(manifest == expected, "expected manifest disagrees with package")
    return manifest


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    make = commands.add_parser("pack")
    make.add_argument("image", type=Path)
    make.add_argument("package", type=Path)
    make.add_argument("manifest", type=Path)
    make.add_argument("--slot-base", type=integer, required=True)
    make.add_argument("--slot-size", type=integer, required=True)
    make.add_argument("--profile", choices=("p1", "vm"), default="p1",
                      help="explicit execution profile; vm requires 4 KiB layout")
    make.add_argument("--member-id", type=integer, default=0)
    make.add_argument("--compact", action="store_true")
    check = commands.add_parser("verify")
    check.add_argument("--elf", type=Path, help="original ELF for compact verification")
    check.add_argument("package", type=Path)
    check.add_argument("manifest", type=Path)
    args = parser.parse_args()
    try:
        if args.command == "pack":
            image = args.image.read_bytes()
            package, manifest = pack(image, args.slot_base, args.slot_size,
                                     PROFILE_P1 if args.profile == "p1" else PROFILE_VM,
                                     compact=args.compact, member_id=args.member_id)
            require(args.package.resolve() != args.manifest.resolve(), "outputs must differ")
            require(not args.package.exists() and not args.manifest.exists(),
                    "output already exists (choose fresh paths)")
            # Exclusive creation also protects against overwriting a racing producer.
            # A failed second write can leave the package; never publish a partial pair.
            with args.package.open("xb") as output:
                output.write(package)
            verify(args.package.read_bytes(), manifest, image)
            with args.manifest.open("x") as output:
                json.dump(manifest, output, sort_keys=True, indent=2)
                output.write("\n")
        else:
            expected = json.loads(args.manifest.read_text())
            require(isinstance(expected, dict), "expected manifest object")
            manifest = verify(args.package.read_bytes(), expected,
                              args.elf.read_bytes() if args.elf else None)
        print(json.dumps(manifest, sort_keys=True))
    except (OSError, ValueError, struct.error) as error:
        parser.exit(1, f"dco-pack: {error}\n")


if __name__ == "__main__":
    main()
