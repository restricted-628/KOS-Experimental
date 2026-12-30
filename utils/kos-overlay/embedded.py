#!/usr/bin/env python3
"""Build a self-contained P1 example with the SDK's normal DCo@ packer."""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile

from project import layout, link_groups, packages, project, resident_check

HERE = Path(__file__).resolve().parent
SDK = HERE.parents[1]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--resident", required=True, type=Path)
    parser.add_argument("--slot-bytes", type=int, default=8192)
    parser.add_argument("members", nargs="+", type=Path)
    args = parser.parse_args()
    prefix = str(Path(os.environ["KOS_CC_BASE"]) / "bin" /
                 (os.environ.get("KOS_CC_PREFIX", "sh-elf") + "-"))
    default = SDK / "utils/ldscripts/shlelf.xc"
    flags = os.environ["KOS_LDFLAGS"].split()
    scripts = [s for s in flags if s.startswith("-T")]
    if len(scripts) != 1 or Path(scripts[0][2:]).resolve() != default:
        parser.error("requires the SDK default resident linker script")
    flags.remove(scripts[0])
    env = dict(os.environ, KOS_LDFLAGS=" ".join(flags))
    script = default.read_text()
    boundary = "_end = .; PROVIDE (end = .);"
    if script.count(boundary) != 1:
        parser.error("unknown resident heap boundary")

    with tempfile.TemporaryDirectory(dir=args.output.parent) as temp:
        work = Path(temp).resolve()
        groups = []
        for source in args.members:
            obj = work / (source.stem + ".o")
            subprocess.run([prefix + "gcc", "-std=gnu17", "-Os", "-ml", "-m4-single",
                            "-Wa,--isa=sh4", "-Wall", "-Wextra", "-Werror",
                            "-ffreestanding", "-fno-pic", "-fno-PIE", "-fno-common",
                            "-fno-unwind-tables", "-fno-asynchronous-unwind-tables",
                            "-c", source, "-o", obj], check=True)
            groups.append((source.stem, obj))

        # Probe the actual resident including its packages. Relink members
        # at the first aligned free address, not at a guessed heap offset.
        base = 0x8c100000
        for stage in ("probe", "final"):
            config = project(dict(
                slots=[dict(name="game", profile="p1", base=base, bytes=args.slot_bytes)],
                members=[dict(name=name, slot="game", elf=name + ".elf")
                         for name, _ in groups]))
            out = work / stage
            link_groups(config, groups, out, prefix + "ld", HERE / "fixture.ld")
            files = packages(config, out)
            header = []
            for name, _ in groups:
                data = files["member_" + name + ".dco"]
                header.append("static const unsigned char ovl_image_" + name +
                              "[] = {" + ",".join(map(str, data)) + "};")
            (out / "images.h").write_text("\n".join(header) + "\n")
            for name in ("dco_project.c", "dco_project.h"):
                (out / name).write_bytes(files[name])
            reserve = layout(config)["slots.ld"].decode() if stage == "final" else ""
            ld = out / "resident.ld"
            ld.write_text(script.replace(boundary, reserve + boundary))
            elf = out / "resident.elf"
            subprocess.run(["kos-cc", "-std=gnu17", "-Wextra", "-Werror",
                            "-I" + str(out), "-T", ld, args.resident, out / "dco_project.c",
                            "-lOVL", "-o", elf], check=True, env=env)
            if stage == "probe":
                symbols = subprocess.check_output([prefix + "nm", elf], text=True)
                end, = [int(line.split()[0], 16) for line in symbols.splitlines()
                        if line.endswith(" _end")]
                base = (end + 31) & ~31

        resident_check(config, elf.read_bytes(), 0x8d000000, 65536, "_end")
        elf.replace(args.output)
        print(f"{args.output}: verified {len(groups)} members, P1 {base:#x}, "
              f"{args.slot_bytes} bytes")


if __name__ == "__main__":
    main()
