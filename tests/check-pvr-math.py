#!/usr/bin/env python3
"""Check math imports and unwanted asset verification in SH-4 graphics objects."""

from pathlib import Path
import subprocess


ROOT = Path(__file__).resolve().parents[1]
ARCH = ROOT / "kernel/arch/dreamcast"
# See doc/history/sh4zam-consumer-audit.md for the precision boundaries.
ROTATION = {"_sinf", "_cosf", "_sincosf"}
ALLOWED = {
    "animation.o": {"_floor", "_fmod", "_fmodf"},
    "pvr_cell.o": ROTATION | {"_floor", "_fmod"},
    "pvr_deform.o": {"_sqrt"},
    "pvr_particle.o": ROTATION,
    "pvr_sprite_geometry.o": ROTATION,
    "pvr_tilemap.o": ROTATION | {"_ceil", "_floor"},
}


def output(*args):
    return subprocess.check_output(args, text=True).strip()


def runtime_checks(member, symbol):
    # Include local definitions as well as imports. Procedural noise in
    # SH4DER is unrelated to packaged asset verification.
    name = symbol.lstrip("_").split(".", 1)[0].lower()
    if name.startswith(("crc32", "payload_crc", "xxh32", "xxh64", "xxh3_", "sha256", "md5")):
        return True
    return member in {"pvr_chunk_wire.o", "pvr_chunk_toon.o"} and name in {
        "pvr_chunk_model_cache_validate", "pvr_chunk_model_two_volume_cache_validate"
    }


def audit(archive, expected, math_symbols):
    members = set(output("sh-elf-ar", "t", archive).splitlines())
    missing = expected - members
    if missing:
        raise SystemExit(f"{archive.name}: missing {sorted(missing)}")
    errors = []
    for line in output("sh-elf-nm", "-A", archive).splitlines():
        fields = line.rsplit(None, 2)
        if len(fields) != 3:
            continue
        prefix, kind, symbol = fields
        member = prefix.split(":")[-2]
        if member not in expected:
            continue
        if runtime_checks(member, symbol) or (
                kind == "U" and symbol in math_symbols and symbol not in ALLOWED.get(member, set())):
            errors.append(f"{member}: unexpected {symbol}")
    if errors:
        raise SystemExit("\n".join(errors))
    print(f"{archive.name}: {len(expected)} graphics objects checked")


def main():
    libm = output("sh-elf-gcc", "-ml", "-m4-single", "-print-file-name=libm.a")
    symbols = {row.split()[-1] for row in
               output("sh-elf-nm", "-g", "--defined-only", libm).splitlines()
               if len(row.split()) == 3}
    if not {"_sqrt", "_sinf", "_fminf"} <= symbols:
        raise SystemExit("Cannot identify SH-4 libm exports")
    pvr = ARCH / "hardware/pvr"
    objects = {src.stem + ".o" for src in pvr.glob("*.c")}
    objects.add("pvr_send_to_ta.o")
    kernel = ROOT / "lib/dreamcast/libkallisti.a"
    high = ROOT / "addons/lib/dreamcast/libPVR.a"
    helpers = {src.stem + ".o" for src in (ROOT / "addons/libPVR/src").glob("*.c")}
    if not helpers or not objects - {"pvr_send_to_ta.o"}:
        raise SystemExit("Missing graphics sources")
    audit(kernel, objects, symbols)
    audit(high, helpers, symbols)
    stale = set(output("sh-elf-ar", "t", kernel).splitlines()) & helpers
    if stale:
        raise SystemExit(f"{kernel.name}: misplaced libPVR objects {sorted(stale)}")
    if "_pvr_state" in output("sh-elf-nm", "-u", high).split():
        raise SystemExit("libPVR accesses private driver state")
    adapters = ROOT / "addons/libsh4der/kos"
    audit(ROOT / "addons/lib/dreamcast/libsh4der.a",
          {src.stem + ".o" for src in adapters.glob("*.c")}, symbols)

    for name in ("libsh4zam.a", "libOVL.a"):
        archive = high.parent / name
        if name == "libOVL.a" and not archive.exists():
            continue  # Optional component.
        audit(archive, set(output("sh-elf-ar", "t", archive).splitlines()), set())


if __name__ == "__main__":
    main()
