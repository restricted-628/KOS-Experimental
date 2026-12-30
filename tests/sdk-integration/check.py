"""Run from a built Dreamcast tree, with the SDK environment loaded."""
import os
from pathlib import Path
import subprocess as sp
import tempfile

base = Path(os.environ["KOS_BASE"])
os.chdir(base)
make = os.environ.get("KOS_MAKE", "make")
prefix = os.environ.get("KOS_CC_PREFIX", "sh-elf")


def run(*args):
    return sp.check_output(args, text=True)


for directory, obj, header in (
    ("kernel/arch/dreamcast/hardware/pvr", "pvr_scene.o", "kernel/arch/dreamcast/include/dc/pvr.h"),
    ("kernel/arch/dreamcast/hardware/maple", "vmu.o", "kernel/arch/dreamcast/include/dc/maple/vmu.h"),
    ("addons/libOVL", "overlay.o", "addons/include/kos/overlay.h"),
):
    cmd = [make, "-sn", "-C", directory, obj]
    assert "kos-cc " not in run(*cmd), f"{obj}: baseline not current"
    assert "kos-cc " in run(*cmd, "-W", base / header), f"{obj}: missed {header}"
    print("dependency:", obj, header)

# The prebuilt firmware path does not require an ARM compiler or object files.
arm = base / "kernel/arch/dreamcast/sound/arm"
if (arm / "main.o").is_file() and Path(os.environ.get("DC_ARM_CC", "")).is_file():
    cmd = [make, "-sn", "-C", arm, "main.o"]
    header = base / "kernel/arch/dreamcast/include/dc/sound/aica_comm.h"
    assert "-c main.c" not in run(*cmd), "ARM firmware baseline not current"
    assert "-c main.c" in run(*cmd, "-W", header), "ARM firmware missed aica_comm.h"
    print("dependency: ARM main.o", header)


def link(name, source, *args):
    elf = Path(tmp) / (name + ".elf")
    sp.run(["kos-cc", "-Iaddons/libVQ", source, *args, "-o", elf], check=True)
    fields = run(prefix + "-size", elf).splitlines()[-1].split()
    print(name, fields[3], "static bytes", flush=True)
    names = {line.split()[-1].lstrip("_") for line in
             run(prefix + "-nm", "--defined-only", elf).splitlines() if line}
    return int(fields[3]), names


with tempfile.TemporaryDirectory() as tmp:
    src = "tests/sdk-integration/consumer.c"
    net = {"net_tcp_shutdown", "net_udp_shutdown", "net_dhcp_job", "net_quiesce_checked"}
    for flags in ("INIT_DEFAULT", "INIT_NONE", "INIT_DEFAULT|INIT_NO_DCLOAD"):
        _, names = link(flags, src, "-DFLAGS=" + flags)
        assert not names & net, (flags, names & net)
    for mode in range(5):
        _, names = link("pointer-" + str(mode), "tests/net-retirement-test/pointer-target.c",
                        "-DTEST_MODE=" + str(mode))
        if mode in (1, 2):
            assert "net_quiesce_checked" in names and "net_init" in names
    _, names = link("net-no-loader", src, "-DFLAGS=INIT_DEFAULT|INIT_NET|INIT_NO_DCLOAD")
    assert {"arch_init_net_no_dcload", "net_init", "eth_init"} <= names
    _, names = link("api", src, "-DGETTERS", "addons/libVQ/libVQ-dc.a")
    assert {"vmu_get_custom_color", "vmu_get_icon_shape", "vq_shared_dc_close"} <= names
    flags = "-DFLAGS=INIT_DEFAULT|INIT_EXPORT"
    full, names = link("full", src, flags)
    small, subset = link("subset", src, flags, "-DSUBSET")
    assert small < full and "vmu_get_icon_shape" in names & subset
    assert "net_tcp_shutdown" not in subset
    members = run(prefix + "-ar", "t", "addons/libkosdec/libKVX/.build/native/libKVX-banked.a")
    assert "snd_gdstream.o" not in members.splitlines()
