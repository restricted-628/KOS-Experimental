#!/usr/bin/env python3
"""Pack sector-aligned resources and emit a trusted resident directory."""
import argparse
import hashlib
import json
from pathlib import Path
import re

from project import number, require, unique_pairs, write_new

KINDS = {"data", "texture", "palette", "package"}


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
        layout = number(row.get("layout", 0))
        require(row["kind"] != "texture" or layout, "missing texture layout")
        digest = ",".join("0x%02x" % b for b in hashlib.sha256(data).digest())
        dep = "NULL"
        if deps:
            dep = f"{name}_deps_{key}"
            lines.append(f'static const uint32_t {dep}[] = {{{",".join(map(str, deps))}}};')
        entries.append(f'    {{{key}, {layout}, OVL_BANK_{row["kind"].upper()}, '
                       f'{len(blob)}, {span}, {length}, {size}, 32, '
                       f'{int("lz4_bytes" in row)}, {{{digest}}}, {dep}, {len(deps)}}},')
        blob.extend(data)
        blob.extend(bytes(span - length))
    lines.extend([f"static const ovl_bank_asset_t {name}_assets[] = {{", *entries, "};",
                  f"static const ovl_bank_catalog_t {name} = "
                  f"{{{name}_assets, {len(rows)}, {len(blob)}}};", ""])
    return {name + ".bin": bytes(blob), name + ".h": "\n".join(lines).encode()}


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("manifest", type=Path)
    cli.add_argument("output", type=Path)
    args = cli.parse_args()
    try:
        rows = json.loads(args.manifest.read_text(), object_pairs_hook=unique_pairs)
        write_new(args.output, build(rows, args.manifest.parent, args.manifest.stem))
    except (OSError, ValueError, TypeError) as error:
        cli.error(str(error))
