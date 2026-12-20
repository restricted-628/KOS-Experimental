#!/usr/bin/env python3
"""Construct AICA firmware, DSP programs and sound assets from source."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import wave
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
DC = Path("kernel/arch/dreamcast")
ARM = DC / "sound/arm"
MODULES = {
    "banks": (0x440, "aica_bank_registry_init"),
    "music": (0xc0080, "aica_music_live_init"),
    "sequence": (0x300, "asql_service"),
    "midi": (0x110000, "aica_music_wire_service_input"),
}


def firmware(modules, dest):
    """Use fresh objects even if the SDK already contains a different profile."""
    if len(set(modules)) != len(modules) or set(modules) - MODULES.keys():
        raise ValueError("expected unique modules from " + ", ".join(MODULES))
    for child, parent in (("music", "banks"), ("sequence", "music"), ("midi", "music")):
        if child in modules and parent not in modules:
            raise ValueError(f"{child} requires {parent}")
    compiler = os.environ.get("DC_ARM_CC")
    if not compiler or not Path(compiler).is_file() or not os.environ.get("DC_ARM_CFLAGS"):
        raise ValueError("source the Dreamcast environment with an ARM compiler")
    objects = ["main.o", "aica.o", "aica_observer.o"]
    if "banks" in modules:
        objects.append("aica_bank_registry.o")
    if "music" in modules:
        objects.append("$(MUSIC_OBJS)")
    if "sequence" in modules:
        objects.append("$(ASQ_OBJS)")
    flags = [os.environ["DC_ARM_CFLAGS"]]
    mask = 0x2f83f
    for name, (feature, _) in MODULES.items():
        if name in modules:
            mask |= feature
        else:
            flags.append("-DAICA_NO_" + name.upper())
    flags.append(f"-DAICA_EXPECTED_FEATURES={mask:#x}")
    with tempfile.TemporaryDirectory(prefix="aica-") as directory:
        stage = Path(directory)
        for sub in (DC / "include", Path("utils/aica-sequence-tool/native")):
            (stage / sub).parent.mkdir(parents=True, exist_ok=True)
            (stage / sub).symlink_to(ROOT / sub, target_is_directory=True)
        for sub in (ARM, Path("tests/aica-firmware-check")):
            (stage / sub).mkdir(parents=True)
            for src in (ROOT / sub).iterdir():
                if src.suffix in (".h", ".c", ".inc", ".s", ".py", ".json") or src.name == "Makefile":
                    shutil.copyfile(src, stage / sub / src.name)
        command = [os.getenv("KOS_MAKE") or "make", "-s", "--no-print-directory",
                   "check-layout", "KOS_BASE=" + str(stage),
                   "FIRMWARE_C_OBJS=" + " ".join(objects), "DC_ARM_CFLAGS=" + " ".join(flags)]
        # Keep the audited libgcc layout, including PC-relative helper calls.
        if "sequence" not in modules:
            command.append("AICA_HELPERS=-Wl,-u,__aeabi_uidiv,-u,__aeabi_idiv,"
                           "-u,__aeabi_ldivmod,-u,__aeabi_uldivmod,-u,__aeabi_lmul")
        build = stage / ARM
        report = json.loads(subprocess.check_output(command, cwd=build, text=True))
        nm = str(Path(compiler).with_name(Path(compiler).name.replace("gcc", "nm")))
        symbols = subprocess.check_output([nm, "prog.elf"], cwd=build, text=True).split()
        for name, (_, symbol) in MODULES.items():
            if (symbol in symbols) != (name in modules):
                raise ValueError(f"unexpected linked implementation for {name}")
        image = (build / "stream.drv").read_bytes()
        if hashlib.sha256(image).hexdigest() != report["image_sha256"]:
            raise ValueError("image changed after validation")
        for name in ("stream.drv", "prog.elf", "prog.map"):
            shutil.copyfile(build / name, dest / name)
    report.update(modules=sorted(modules), features=hex(mask))
    return report


def unique(pairs):
    result = {}
    for name, value in pairs:
        if name in result:
            raise ValueError("duplicate key " + name)
        result[name] = value
    return result


def build(args):
    dest = args.output.resolve()
    if dest.exists():
        raise ValueError("choose a new output directory")
    with tempfile.TemporaryDirectory(dir=dest.parent, prefix=".aica-") as staging:
        directory = Path(staging)
        if args.action == "firmware":
            report = firmware(args.modules, directory)
        elif args.action == "preview":
            import project
            report = project.preview(args.source, args.id, directory, args.frames)
        else:
            import programs
            spec = json.loads(args.source.read_text(), object_pairs_hook=unique)
            if args.action == "pack":
                import project
                report = project.build(spec, args.source.parent, directory)
            else:
                report = programs.build(ROOT, spec, directory)
        text = json.dumps(report, indent=2, sort_keys=True) + "\n"
        (directory / "manifest.json").write_text(text)
        directory.rename(dest)
        print(text, end="")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="action", required=True)
    fw = sub.add_parser("firmware", help="build the ARM driver and check its layout")
    fw.add_argument("output", type=Path)
    fw.add_argument("--modules", nargs="*", default=list(MODULES),
                    help="banks music sequence midi (omit option for all, empty for core)")
    dsp = sub.add_parser("dsp", help="construct validated native DSP program and return images")
    dsp.add_argument("source", type=Path)
    dsp.add_argument("output", type=Path)
    pack = sub.add_parser("pack", help="build a native mixed sound pack and cue definitions")
    pack.add_argument("source", type=Path)
    pack.add_argument("output", type=Path)
    preview = sub.add_parser("preview", help="export a WAV or a stem mix from a pack")
    preview.add_argument("source", type=Path)
    preview.add_argument("id", type=int)
    preview.add_argument("output", type=Path)
    preview.add_argument("--frames", type=int, default=480000)
    args = parser.parse_args()
    try:
        build(args)
    except (ValueError, OSError, wave.Error, EOFError, subprocess.CalledProcessError) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
