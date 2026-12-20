# Host tools

The [utilities Makefile](Makefile) lists the tools built with the SDK and the additional NAOMI targets. Other tools have their own build and run instructions. Start with the [programmer’s manual](../doc/README.md) to find the runtime API that consumes an asset.

| Task | Tools |
| --- | --- |
| Build code or load a member into a resident slot | [Compiler toolchain](kos-chain/README.md), [overlay tools](kos-overlay/README.md) |
| Prepare a Chunk model | [Convert](pvr-model-convert/), [inspect](pvr-model-inspect/), [render](../doc/manual/chunk.md) |
| Cook textures and sprites | [pvrtex](pvrtex/), [libVQ](../addons/libvq/README.md), [PTX1](pvrtex/ptx.py), [cell converter](pvr-cell-convert/README.md) |
| Prepare sound data | [Banks](aica-bank-tool/README.md), [sequence resources](aica-sequence-tool/README.md), [DSP](aica-dsp-tool/README.md) |
| Check audio behavior | [Music client](aica-music-client/README.md), [firmware checks](aica-firmware-check/README.md) |
| Check the SDK | [Manual links](check-docs.py), [PVR math](check-pvr-math.py), [SH4ZAM](check-sh4zam-source.py), [SH4DER](check-sh4der-source.py) |

## Host tests

Self-contained C host tests that include `Makefile.host-test` use KOS's GNU17
language mode by default. Run `./run-host-tests.sh gnu17 [compiler]` for the
target-fidelity lane or `./run-host-tests.sh c23 [compiler]` for the strict
C23 `-pedantic` lane. Compilers that still spell the final language mode
`c2x` are detected automatically.

## Utility directory

- [**bin2c**](bin2c/): Converts a binary file to a C integer array for inclusion in a source file
- [**bin2o**](bin2o/): Converts a binary file to an object file for linking into a project
- [**bincnv**](bincnv/): An ELF to BIN conversion testing utility
- [**blender**](blender/): A Python-based Blender export plugin
- [**cmake**](cmake/): CMake configuration files to build KOS projects using CMake
- [**kos-chain**](kos-chain/): Scripts to assist in building compiler toolchains for KallistiOS
- [**dcbumpgen**](dcbumpgen/): Generates PVR bumpmap textures from JPG and PNG files
- [**elf2bin**](elf2bin/): Script to convert ELF files to BIN programs
- [**genexports**](genexports/): Scripts used by KallistiOS's build system to generate symbol exports
- [**genromfs**](genromfs/): Generates romfs filesystems for embedding into KOS binaries
- [**gentexfont**](gentexfont/): Creates TXF font files from X11 fonts
- [**build_wrappers**](build_wrappers/): Tool wrappers used by the KallistiOS build system
- [**ipload**](ipload/): A simple Python-based IP uploader for use with Marcus Comstedt's IPLOAD
- [**isotest**](isotest/): A PC-based iso9660 driver for testing KOS iso9660 filesystem code
- [**kmgenc**](kmgenc/): Stores images as PVR textures in a KMG container
- [**ldscripts**](ldscripts/): Linker scripts used by KallistiOS's build system
- [**makeip**](makeip/): Generates Initial Program bootstrap files (IP.BIN)
- [**naomibintool**](naomibintool/): Builds a NAOMI ROM from ELF or BIN files
- [**naominetboot**](naominetboot/): Uploads a program to a NAOMI NetDIMM
- [**pvr-model-convert**](pvr-model-convert/): Converts an explicit triangulated OBJ subset into bounded Chunk model streams
- [**pvr-model-inspect**](pvr-model-inspect/): Validates bounded Chunk model streams and reports their structure
- [**rdtest**](rdtest/): A PC-based romdisk driver for testing KOS romdisk filesystem code
- [**scramble**](scramble/): Scrambles Dreamcast binaries to prepare for loading from disc
- [**version**](version/): A utility to write the KallistiOS version to the header of project files
- [**vqenc**](vqenc/): Compresses image files using the Dreamcast's Vector Quantization algorithm
- [**wav2adpcm**](wav2adpcm/): Converts audio data between WAV and ADPCM formats
