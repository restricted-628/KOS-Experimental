#!/usr/bin/env python3
"""Pack PVR and DcTx textures into a PVM with an optional fast lookup directory."""
import argparse
from pathlib import Path
from struct import pack, unpack_from
from hashlib import sha256


def dimension(n):
    return 8 <= n <= 1024 and not (n & (n - 1))


def pvr(path, raw, bank, ident):
    if raw[:4] == b'GBIX':
        if len(raw) < 12 or unpack_from('<I', raw, 4)[0] < 4:
            raise ValueError(f'{path}: truncated GBIX')
        size, ident = unpack_from('<II', raw, 4)
        raw = raw[8 + size:]
    if len(raw) < 16 or raw[:4] != b'PVRT':
        raise ValueError(f'{path}: expected PVRT')
    n, fmt, kind, w, h = unpack_from('<IBB2xHH', raw, 4)
    # Standalone pvrtex files include the chunk header in their size.
    if (n not in (len(raw), len(raw) - 8) or not dimension(w) or not dimension(h)
            or fmt >= 5 or bank is not None or kind not in (1, 2, 3, 4, 9, 13, 16, 17, 18)):
        raise ValueError(f'{path}: unsupported PVR, use DcTx for indexed layouts')
    mip = kind in (2, 4, 17, 18)
    vq = kind in (3, 4, 16, 17)
    if (mip or vq) and w != h:
        raise ValueError(f'{path}: expected square texture')
    cb = 256 if vq else 0
    if kind in (16, 17):
        cb = 16 if w <= 16 else (64 if mip else 32) if w == 32 else 128 if w == 64 and not mip else 256
    data = (bytes(4) if kind == 2 else b'') + raw[16:]
    length = w * h * 2 + ((2 * w * w + 16) // 3 if mip else 0)
    if vq:
        length = 8 * cb + (length + 7) // 8
    if not length <= len(data) < length + 32:
        raise ValueError(f'{path}: inconsistent PVR image length')
    return (fmt, 3 if vq else int(kind == 9), w, h, mip, cb), data[:length], b'', ident


def texture(path, bank, ident):
    raw = path.read_bytes()
    if raw[:4] in (b'GBIX', b'PVRT'):
        return pvr(path, raw, bank, ident)
    if len(raw) < 32 or raw[:4] != b'DcTx':
        raise ValueError(f'{path}: expected a DcTx texture')
    size, version, extra, cb, pal, w, h, mode = unpack_from('<IBBBBHHI', raw, 4)
    fmt = (mode >> 27) & 7
    mips, vq, linear, stride = (bool(mode & (1 << b)) for b in (31, 30, 26, 25))
    if (size != len(raw) or version or extra or any(raw[20:32]) or
            mode & 0x01fff800 or fmt == 7 or not dimension(h) or
            not (32 <= w <= 992 and w % 32 == 0 if stride else dimension(w)) or
            (stride and (not linear or (mode >> 6) & 31 != w // 32)) or
            (linear and (vq or mips or fmt >= 5)) or (mips and w != h) or
            (not vq and cb)):
        raise ValueError(f'{path}: unsupported or inconsistent DcTx layout')

    layout = 3 if vq else 2 if stride else 1 if linear else 0
    entries = cb + 1 if vq else 0
    bits = {5: 4, 6: 8}.get(fmt, 16)
    length = w * h * bits // 8
    if mips:
        # Use the PVR's padded mip offsets, in encoded bytes.
        offset = (2 * w * w + 16) // 3
        length += offset // (16 // bits)
    if vq:
        length = entries * 8 + (length + 7) // 8
    if size != 32 + ((length + 31) & ~31) or any(raw[32 + length:]):
        raise ValueError(f'{path}: unexpected encoded size or padding')

    if (vq and mips and fmt >= 5 and entries < 256 and
            min(raw[32 + entries * 8:32 + length]) < 256 - entries):
        raise ValueError(f'{path}: index outside compact codebook')

    colors = b''
    if fmt >= 5:
        limit = 1 << bits
        if bank is None or not 0 <= bank < 1024 // limit or pal >= limit:
            raise ValueError(f'{path}: specify a valid PAL{bits} bank')
        dpal = Path(str(path) + '.pal').read_bytes()
        if dpal[:8] != pack('<4sI', b'DPAL', pal + 1) or len(dpal) != 8 + 4 * (pal + 1):
            raise ValueError(f'{path}: invalid or mismatched DPAL')
        colors = dpal[8:]
    elif bank is not None or pal:
        raise ValueError(f'{path}: non-indexed textures cannot use a palette')
    return (fmt, layout, w, h, mips, entries), raw[32:32 + length], colors, ident


def chunk(tag, body, alignment=32, bias=0):
    body += bytes(-(8 + len(body) - bias) % alignment)
    return pack('<4sI', tag, len(body)) + body


def category(fmt, layout, w, h, mips, entries):
    if layout == 3:
        if fmt < 5 and w == h:
            if entries == 256:
                return 3 + mips
            small = 16 if w <= 16 else (64 if mips else 32) if w == 32 else 128
            if w <= 64 and entries == small and not (w == 64 and mips):
                return 16 + mips
    elif layout == 1:
        return 9
    elif layout == 0:
        if fmt >= 5 and not mips:
            return 5 if fmt == 5 else 7
        if fmt < 5:
            return 18 if mips else 1 if w == h else 13
    # Private layout. Readers need the KOSX row to interpret this image.
    return 0x80


def assemble(header, metadata, images, direct):
    """One sorted KOSX row per physical PVRT. All offsets are PVM-relative."""
    table_bytes = 16 + 32 * len(images)
    # Include padding in chunk lengths. The following PVRT header must
    # stay outside the previous image's DMA range, even for exact sectors.
    alignment = 2048 if direct else 32
    prefix = chunk(b'PVMH', header, alignment, -(table_bytes + len(metadata) + 16))
    base = len(prefix) + table_bytes
    first = base + len(metadata)
    payload = bytearray()
    rows = bytearray()
    for i, (ident, fields, kind, data, pal, colors, bank) in enumerate(images):
        fmt, layout, w, h, mip, entries = fields
        pos = first + len(payload) + 16
        span = (len(data) + 2047) & ~2047 if direct else 0
        if pos + max(len(data), span) > 0xffffffff:
            raise ValueError('PVM exceeds 32-bit offsets')
        rows += pack('<HBBHHHHIIIIHBx', ident, *fields, pos, len(data), span,
                     base + pal if pal else 0, colors, bank)
        if direct:
            # Native indexed VQ fetches a complete final 64-bit word.
            if fmt >= 5 and layout == 3 and mip:
                data += data[-1:] * (-len(data) % 8)
            data += bytes(span - len(data))
        body = pack('<BB2xHH', fmt, kind, w, h) + data
        payload += chunk(b'PVRT', body, 1 if direct and i + 1 == len(images) else alignment)
    total = first + len(payload)
    if total > 0xffffffff:
        raise ValueError('PVM exceeds 32-bit offsets')
    index = pack('<4sIII', b'KOSX', 8 + len(rows), first, total)
    return prefix + index + rows + metadata + payload


def archive(specs, standard=False, direct=False):
    if not specs or (standard and direct):
        raise ValueError('expected textures and a compatible PVM mode')
    inputs = {}
    for spec in specs:
        key, sep, path = spec.partition('=')
        number, colon, bank = key.partition(':')
        ident = int(number, 0)
        if not sep or not path or not 0 <= ident <= 8191 or ident in inputs:
            raise ValueError(f'invalid or duplicate texture ID in {spec}')
        inputs[ident] = (Path(path), int(bank, 0) if colon else None)

    count = len(inputs)
    if standard and sorted(inputs) != list(range(count)):
        raise ValueError('standard PVM requires dense IDs starting at zero')
    names, palettes, payload = bytearray(), bytearray(), bytearray()
    rows = []
    largest_index = 0
    for i, (ident, (path, bank)) in enumerate(sorted(inputs.items())):
        fields, image, colors, global_index = texture(path, bank, ident)
        largest_index = max(largest_index, global_index)
        fmt, layout, w, h, mips, entries = fields
        kind = category(*fields)
        if standard and kind == 0x80:
            raise ValueError(f'{path}: layout requires the PVM extension')
        name = path.stem.encode('shift_jis')
        if len(name) > 28:
            raise ValueError(f'{path}: PVM name exceeds 28 bytes')
        bank16 = (bank or 0) * (16 if fmt == 6 else 1)
        status = ((h.bit_length() - 3) << 4) | (w.bit_length() - 3)
        names += pack('<H28sBBHI', i, name, fmt, kind, status, global_index | bank16 << 26)
        pal = 0
        if colors:
            palettes += chunk(b'PVPN', name + b'\0')
            pal = len(palettes) + 16
            palettes += chunk(b'PVPL', pack('<4H', 3, bank16, 0, len(colors)//4) + colors)
        if standard:
            payload += chunk(b'PVRT', pack('<BB2xHH', fmt, kind, w, h) + image)
        else:
            rows.append((ident, fields, kind, image, pal, len(colors)//4, bank or 0))

    if palettes and largest_index >= 1 << 26:
        raise ValueError('PVM palette banks share the upper six global index bits')
    flags = 0x10f | (0x1c00 if palettes else 0)
    header = pack('<HH', flags, count) + names
    if standard:
        return chunk(b'PVMH', header, bias=16) + palettes + payload
    return assemble(header, palettes, rows, direct)


def palette32(mode, value):
    if mode == 2:  # ARGB4444
        return sum(((value >> (4 * i)) & 15) * 17 << (8 * i) for i in range(4))
    green = 63 if mode == 1 else 31
    alpha = 255 if mode == 1 or value & 0x8000 else 0
    r = (value >> (11 if mode == 1 else 10)) & 31
    g, b = (value >> 5) & green, value & 31
    return alpha << 24 | (r * 255 // 31) << 16 | (g * 255 // green) << 8 | b * 255 // 31


def index_pvm(source, direct=False):
    """Index a plain PVM without renumbering or decoding its images."""
    raw = source.read_bytes()
    if len(raw) < 12 or raw[:4] != b'PVMH':
        raise ValueError('expected PVMH')
    length, flags, count = unpack_from('<IHH', raw, 4)
    stride = 2 + 28 * bool(flags & 1) + 2 * bool(flags & 2) + 2 * bool(flags & 4)
    stride += 4 * bool(flags & 0x408)
    end = 4 + count * stride
    if flags & ~0x1fff or not 0 < count <= 8192 or not end <= length <= len(raw) - 8:
        raise ValueError('invalid model list')
    header = bytearray(raw[8:8 + end])
    slots = {}
    for i in range(count):
        at = 4 + i * stride
        physical, = unpack_from('<H', header, at)
        if physical >= count or physical in slots:
            raise ValueError('invalid or duplicate PVRT ordinal')
        slots[physical] = at

    meta, palettes, images = bytearray(), {}, []
    pos = length + 8
    while pos < len(raw):
        if len(raw) - pos < 8:
            raise ValueError('truncated chunk')
        tag, n = unpack_from('<4sI', raw, pos)
        stop = pos + 8 + n
        if stop > len(raw) or tag in (b'PVMH', b'KOSX'):
            raise ValueError('expected a complete plain PVM')
        record = raw[pos:stop]
        pos = stop
        if tag != b'PVRT':
            if images:
                raise ValueError('expected metadata before images')
            if tag == b'PVPL':
                if n < 8:
                    raise ValueError('short palette')
                mode, bank, start, colors = unpack_from('<4H', record, 8)
                width = 4 if mode in (3, 6) else 2
                if (mode not in (0, 1, 2, 3, 6) or bank >= 64 or start or not colors or
                        8 + colors * width > n or bank in palettes or bank * 16 + colors > 1024):
                    raise ValueError('expected distinct palettes starting at color zero')
                if width == 2:
                    values = unpack_from(f'<{colors}H', record, 16)
                    argb = b''.join(pack('<I', palette32(mode, c)) for c in values)
                    record = chunk(tag, pack('<4H', 3, bank, 0, colors) + argb)
                palettes[bank] = (len(meta) + 16, colors)
            meta += record
            continue
        i = len(images)
        if i >= count or n < 8:
            raise ValueError('invalid PVRT count or length')
        at = slots[i]
        fmt, kind, w, h = unpack_from('<BB2xHH', record, 8)
        bank = colors = pal = 0
        if fmt in (5, 6):
            if kind not in (5, 7) or not dimension(w) or not dimension(h):
                raise ValueError('unsupported indexed layout')
            unit = 1 if fmt == 5 else 16
            bank16 = header[at + stride - 1] >> 2 if flags & 0x400 else 0
            pal, colors = palettes.get(bank16, (0, 0))
            if bank16 % unit or not 0 < colors <= unit * 16:
                raise ValueError('missing or incompatible palette')
            bank = bank16 // unit
            size = w * h // (2 if fmt == 5 else 1)
            if not size <= n - 8 < size + 32:
                raise ValueError('bad indexed image length')
            data = record[16:16 + size]
            fields = (fmt, 0, w, h, False, 0)
        else:
            fields, data, _, _ = pvr(source, record, None, i)
            if kind == 2:
                kind = 18  # pvr() restored the missing four mip bytes.
                if flags & 2:
                    header[at + 3 + 28 * bool(flags & 1)] = kind
        images.append((i, fields, kind, data, pal, colors, bank))
    if len(images) != count:
        raise ValueError('missing PVRT records')
    return assemble(header, meta, images, direct)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument('--standard', action='store_true', help='omit KOSX, require standard layouts')
    mode.add_argument('--direct', action='store_true', help='reserve sector-aligned DMA ranges')
    parser.add_argument('--index', type=Path, help='index an existing plain PVM')
    parser.add_argument('--verify', action='store_true', help='compare existing output to the inputs')
    parser.add_argument('output', type=Path)
    parser.add_argument('textures', nargs='*', metavar='ID[:BANK]=FILE')
    args = parser.parse_args()
    try:
        if args.output.suffix != '.pvm':
            raise ValueError('expected .pvm output')
        if args.index and (args.textures or args.standard):
            raise ValueError('--index replaces texture arguments and requires KOSX')
        data = (index_pvm(args.index, args.direct) if args.index else
                archive(args.textures, args.standard, args.direct))
        if not args.verify:
            with args.output.open('xb') as output:
                output.write(data)
        if sha256(args.output.read_bytes()).digest() != sha256(data).digest():
            raise ValueError('staged PVM differs from the source build')
    except (ValueError, OSError) as error:
        parser.error(str(error))
