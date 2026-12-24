#!/usr/bin/env python3
"""Pack sector-aligned resources and emit a trusted resident directory."""
import argparse
import ctypes
import functools
import hashlib
import json
import os
from pathlib import Path
import re
import shlex
import subprocess
import tempfile

from dco_pack import validate_package
from project import number, require, unique_pairs, verify_files, write_new

KINDS = {"data", "texture", "palette", "package"}


@functools.lru_cache(maxsize=1)
def raw_decoder():
    """Use the addon's pinned block decoder, built once per host process."""
    source = Path(__file__).resolve().parents[2] / "addons/libLZ4/upstream/lib/lz4.c"
    require(source.is_file(), "initialize the addons/libLZ4/upstream submodule")
    with tempfile.TemporaryDirectory(prefix="ovl-lz4-") as temp:
        library = Path(temp) / "lz4.so"
        cc = shlex.split(os.environ.get("HOST_CC", "cc"))
        result = subprocess.run([*cc, "-shared", "-fPIC", "-O1", str(source), "-o", str(library)])
        require(result.returncode == 0, "could not build the host LZ4 decoder with HOST_CC")
        decode = ctypes.CDLL(str(library)).LZ4_decompress_safe
        decode.argtypes = (ctypes.c_char_p, ctypes.c_void_p, ctypes.c_int, ctypes.c_int)
        decode.restype = ctypes.c_int
        return decode


def build(rows, root, name):
    require(re.fullmatch("[a-z][a-z0-9_]*", name), "bad bank name")
    require(isinstance(rows, list) and rows, "expected nonempty resource list")
    pending = {}
    for row in rows:
        require(isinstance(row, dict) and {"id", "kind", "file"} <= row.keys() and
                row.keys() <= {"id", "kind", "file", "layout", "requires", "lz4_bytes"},
                "bad resource fields")
        key = number(row["id"])
        require(key and key not in pending, "invalid or duplicate asset id")
        require(row["kind"] in KINDS, "unknown kind")
        path = Path(row["file"])
        require(not path.is_absolute() and ".." not in path.parts, "bad input path")
        deps = row.get("requires", [])
        require(isinstance(deps, list), "bad dependencies")
        deps = [number(i) for i in deps]
        require(len(set(deps)) == len(deps), "duplicate dependency")
        pending[key] = (row, deps)
    lines = ['#include <kos/ovl_bank.h>']
    entries, done = [], set()
    blob = bytearray()
    while pending:
        key = next((k for k in sorted(pending) if done.issuperset(pending[k][1])), None)
        require(key is not None, "cycle or missing dependency")
        row, deps = pending.pop(key)
        done.add(key)
        data = (root / row["file"]).read_bytes()
        length = len(data)
        size = number(row.get("lz4_bytes", length))
        span = (length + 2047) & ~2047
        require(0 < size <= 0x7fffffff and length and
                len(blob) + span <= 0x7fffffff, "invalid resource extent")
        payload = data
        if "lz4_bytes" in row:
            # Even a long match adds at most 255 bytes per extension byte.
            require(size <= 255 * length, "impossible LZ4 output length")
            payload = bytearray(size)
            dest = ctypes.addressof(ctypes.c_char.from_buffer(payload))
            require(raw_decoder()(data, dest, length, size) == size,
                    "invalid LZ4 block or decoded length")
        if row["kind"] == "package":
            validate_package(payload)
        layout = number(row.get("layout", 0))
        require(row["kind"] != "texture" or layout, "missing texture layout")
        # The SH linker coalesces equal texture markers across catalogs.
        # Only a pointer is needed for sharing, never a readback from VRAM.
        marker = "NULL"
        if row["kind"] == "texture":
            symbol = "ovl_texture_" + hashlib.sha256(data).hexdigest()
            lines.extend([f"#ifndef {symbol}_defined", f"#define {symbol}_defined",
                          f"unsigned char {symbol} __attribute__((weak));", "#endif"])
            marker = "&" + symbol
        dep = "NULL"
        if deps:
            dep = f"{name}_deps_{key}"
            lines.append(f'static const uint32_t {dep}[] = {{{",".join(map(str, deps))}}};')
        entries.append(f'    {{{key}, {layout}, OVL_BANK_{row["kind"].upper()}, '
                       f'{len(blob)}, {span}, {length}, {size}, 32, '
                       f'{int("lz4_bytes" in row)}, {marker}, {dep}, {len(deps)}}},')
        begin = len(blob)
        blob.extend(data)
        blob.extend(bytes(span - length))
        require(len(blob) == begin + span and not any(blob[begin + length:]),
                "invalid bank sector padding")
    lines.extend([f"static const ovl_bank_asset_t {name}_assets[] = {{", *entries, "};",
                  f"static const ovl_bank_catalog_t {name} = "
                  f"{{{name}_assets, {len(rows)}, {len(blob)}}};", ""])
    return {name + ".bin": bytes(blob), name + ".h": "\n".join(lines).encode()}


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("--verify", action="store_true", help="check an existing output directory")
    cli.add_argument("manifest", type=Path)
    cli.add_argument("output", type=Path)
    args = cli.parse_args()
    try:
        rows = json.loads(args.manifest.read_text(), object_pairs_hook=unique_pairs)
        outputs = build(rows, args.manifest.parent, args.manifest.stem)
        (verify_files if args.verify else write_new)(args.output, outputs)
    except (OSError, ValueError, TypeError) as error:
        cli.error(str(error))
