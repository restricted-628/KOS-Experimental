#!/usr/bin/env python3
"""Verify the unmodified SH4DER-PVR dependency and direct header links."""
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[1]
SUBMODULE = "addons/libsh4der/upstream"
PIN = "9403c44ee53d43bff3bb327c16c003d0794a5200"
MATHS_PATH = "addons/libkosmaths/upstream"
MATHS_PIN = "32dff51c63659af4e4fa6dd6ba664df93b3fc2f6"
URL = "https://github.com/JiltedValkyrie/SH4DER-PVR.git"


def git(root, *args):
    return subprocess.check_output(["git", "-C", str(root), *args], text=True).strip()


def verify():
    vendor = ROOT / SUBMODULE
    if not (vendor / ".git").exists():
        raise ValueError("initialize the pinned submodule first")
    if git(ROOT, "ls-files", "--stage", SUBMODULE).split() != ["160000", PIN, "0", SUBMODULE]:
        raise ValueError("SH4DER-PVR index pin differs from the reviewed revision")
    if git(ROOT, "config", "--file", ".gitmodules", "--get", f"submodule.{SUBMODULE}.url") != URL:
        raise ValueError("unexpected SH4DER-PVR repository")
    if Path(git(vendor, "rev-parse", "--show-toplevel")).resolve() != vendor.resolve():
        raise ValueError("vendor path is not its own repository")
    if git(vendor, "rev-parse", "HEAD") != PIN or git(vendor, "status", "--porcelain", "--untracked-files=all"):
        raise ValueError("vendor checkout is not the clean reviewed pin")
    if git(ROOT, "config", "--file", ".gitmodules", "--get", f"submodule.{MATHS_PATH}.url") != "https://github.com/JiltedValkyrie/kosmaths.git":
        raise ValueError("unexpected KOSMOS Maths repository")
    maths = ROOT / MATHS_PATH
    if not (maths / ".git").exists():
        raise ValueError("initialize addons/libkosmaths/upstream submodule")
    if git(ROOT, "ls-files", "--stage", MATHS_PATH).split() != ["160000", MATHS_PIN, "0", MATHS_PATH]:
        raise ValueError("unexpected KOSMOS Maths gitlink")
    if git(maths, "rev-parse", "HEAD") != MATHS_PIN or git(maths, "status", "--porcelain", "--untracked-files=all"):
        raise ValueError("KOSMOS Maths checkout is not the clean reviewed pin")
    links = [("sh4der", vendor / "include"), ("sh4dow_dc.h", vendor / "include/sh4dow_dc.h")]
    for header in ("ksma_block2d.h", "ksma_cdefs.h", "ksma_colour.h",
                   "ksma_decal_proj.h", "ksma_envmap.h", "ksma_exp.h",
                   "ksma_fill.h", "ksma_fog_linear.h", "ksma_idct8x8.h",
                   "ksma_light2_pass.h", "ksma_light_zone.h", "ksma_mesh.h",
                   "ksma_mesh_lit.h", "ksma_mesh_lit2.h", "ksma_mesh_ram.h",
                   "ksma_mesh_ram_lit.h", "ksma_overbright.h", "ksma_pcm.h", "ksma_planes.h",
                   "ksma_pointlight.h", "ksma_proj_uv.h", "ksma_project.h",
                   "ksma_ray_cylinder.h", "ksma_refract_uv.h", "ksma_seam.h",
                   "ksma_seam_pair.h", "ksma_shadow.h", "ksma_skin.h",
                   "ksma_sqsend.h", "ksma_strips.h", "ksma_ta_bytes.h",
                   "ksma_tri_row.h", "ksma_twiddle.h", "ksma_vertex.h",
                   "ksma_xform.h", "ksma_xmtrx.h"):
        links.append((header, maths / "include" / header))
        links.append((f"kosmaths/{header}", maths / "include" / header))
    for name, target in links:
        link = ROOT / "addons/include" / name
        if not link.is_symlink() or link.resolve(strict=True) != target:
            raise ValueError(f"unexpected public header link: {name}")
    for license_path in (vendor / "LICENSE", maths / "LICENSE", ROOT / "addons/libsh4der/LICENSE.SH4DOW-DC"):
        if not license_path.is_file():
            raise ValueError(f"missing dependency license: {license_path}")


if __name__ == "__main__":
    try:
        verify()
    except (ValueError, OSError, subprocess.CalledProcessError) as error:
        raise SystemExit(f"SH4DER-PVR verification failed: {error}") from error
    print(f"SH4DER-PVR: clean pinned dependency {PIN}")
