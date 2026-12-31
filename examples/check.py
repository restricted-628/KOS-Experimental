#!/usr/bin/env python3
"""Build copyable Dreamcast programs in empty directories, without a loader."""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
PROJECTS = ROOT / "examples/dreamcast/drop-in"
# Each case lists its source inputs and the behavior to try on launch.
CASES = {
    "pvr-frame": ((), "Look for a shaded triangle for three seconds."),
    "graphics": (("palette.c",), "Look for a gold bar moving over a blue panel."),
    "chunk-model": (("gem.obj",), "Watch a lit gem rotate for ten seconds."),
    "local-players": ((), "Join on two pads and reconnect the first player."),
    "settings": ((), "Change the blue level with Left and Right."),
    "menu-sound": ((), "Press A to play a menu click."),
    "save-payload": ((), "Expect 1,025 bytes restored in RAM and one VMU block."),
    "asset-pack": (("title.txt", "start.txt"), "Read both menu messages in pack order."),
    "pvm-disc": (("tile.py",), "Build the disc target and boot the CDI to see a four-color tile."),
    "voice-bank": (("silence.py",), "Expect 2,000 mono samples at 22,050 Hz. No sound device is used."),
    "overlay": (("bonus.c",), "Expect scores of 100 and 300."),
}


def run(folder, *command):
    print("+", *command, flush=True)
    # Test each copied game on its own terms, even from a recursive make.
    env = os.environ.copy()
    for key in ("MAKEFLAGS", "MFLAGS", "MAKEOVERRIDES", "KOS_COMPONENTS"):
        env.pop(key, None)
    subprocess.run(command, cwd=folder, env=env, check=True)


def build(name, folder, make):
    files, behavior = CASES[name]
    folder.mkdir()
    for filename in ("Makefile", "main.c", *files):
        shutil.copy2(PROJECTS / name / filename, folder)
    run(folder, make, "all")
    elf = folder / (name + ".elf")
    with elf.open("rb") as stream:
        header = stream.read(20)
    # Little-endian ELF32, ET_EXEC and EM_SH.
    if len(header) != 20 or header[:6] != b"\x7fELF\x01\x01" or header[16:] != b"\x02\0*\0":
        raise ValueError(f"{elf} is not an SH executable")
    size = os.environ.get("KOS_SIZE") or os.environ.get("KOS_CC_PREFIX", "sh-elf") + "-size"
    run(folder, size, elf.name)
    if name == "pvm-disc":
        run(folder, sys.executable, ROOT / "utils/pvrtex/pvm.py", "--direct",
            "--verify", "tiles.pvm", "0=tile.pvr")
    if name in ("asset-pack", "voice-bank"):
        if name == "asset-pack":
            codec, archive, inputs = "AFS", "messages.afs", files
        else:
            codec, archive, inputs = "ACX", "voices.acx", ("silence.ahx",)
        tool = ROOT / f"addons/libKOSdec/lib{codec}/.build/host" / codec.lower()
        # Exercise replacement as well as initial creation. Leave a kept
        # project with the original inputs and the files a developer expects.
        run(folder, make, "-W", inputs[-1], "all")
        run(folder, tool, "extract", archive, "unpacked")
        for index, filename in enumerate(inputs):
            member = folder / "unpacked" / f"{index:010}.bin"
            if member.read_bytes() != (folder / filename).read_bytes():
                raise ValueError(f"{archive} member {index} differs from {filename}")
        shutil.rmtree(folder / "unpacked")
        print("PASS host pack, repack and extraction")
    print(f"PASS {name} · linked {elf.name}. On launch: {behavior}", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--list", action="store_true", help="show cases without building")
    parser.add_argument("--out", type=Path, help="keep projects in a new directory")
    parser.add_argument("cases", nargs="*", help="case names (default: all)")
    args = parser.parse_args()
    if args.list:
        for name, (_, behavior) in CASES.items():
            print(f"{name:16} {behavior}")
        return 0
    names = list(dict.fromkeys(args.cases or CASES))
    for name in names:
        if name not in CASES:
            parser.error(f"unknown case {name!r}. Use --list.")
    if os.environ.get("KOS_ARCH") != "dreamcast" or Path(os.environ.get("KOS_BASE", "/")).resolve() != ROOT:
        parser.error("Source this checkout's Dreamcast environ.sh first.")
    if not (ROOT / "lib/dreamcast/libkallisti.a").is_file():
        parser.error("Build this SDK first with the sdk target.")
    make = os.environ.get("KOS_MAKE", "make")
    # Run each project independently. A batch can report more than one failure.
    failed = []
    with tempfile.TemporaryDirectory(prefix="kos-games-") as tmp:
        out = args.out.resolve() if args.out else Path(tmp)
        if args.out:
            try:
                out.mkdir()
            except OSError as exc:
                parser.error(str(exc))
        for name in names:
            try:
                build(name, out / name, make)
            except (OSError, ValueError, subprocess.CalledProcessError) as exc:
                failed.append(name)
                print(f"FAIL {name} · {exc}", file=sys.stderr)
        print(f"{len(names)-len(failed)}/{len(names)} linked. No programs launched.")
        if args.out:
            print("Projects:", out)
    if failed:
        print("Failed:", *failed, file=sys.stderr)
    return int(bool(failed))


if __name__ == "__main__":
    sys.exit(main())
