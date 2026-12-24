# Host development tools

Use these programs on the development machine to build code, convert assets and package a Dreamcast application. The [SDK Makefile](Makefile) selects the tools built by default. NAOMI builds add the ROM builder and network loader. The other tools have their own prerequisites.

From the repository root, source the [SDK environment](../doc/manual/system.md#first-build) and build the tools. To rebuild only one tool, give Make its directory.

```sh
gmake -C utils
gmake -C utils/pvr-model-convert
```

## Prepare assets

| Input | Tool | Output |
| --- | --- | --- |
| OBJ, glTF or GLB | [pvr-model-convert](pvr-model-convert/README.md) | Chunk vertex and polygon streams, C source or a packed asset |
| Chunk streams | [pvr-model-inspect](pvr-model-inspect/README.md) | Structural validation and model statistics |
| Atlas and cell manifest | [pvr-cell-convert](pvr-cell-convert/README.md) | Sprite geometry in C and a CELL animation asset |
| Texture images | [pvrtex](pvrtex/), [vqenc](vqenc/), [kmgenc](kmgenc/) | PVR texture data, VQ compression or KMG files |
| PVR or DcTx texture files | [pvm.py](pvrtex/pvm.py) | PVM archives for the [texture loader](../doc/manual/textures.md) |
| Height maps | [dcbumpgen](dcbumpgen/) | PVR bump maps |
| TrueType, OpenType or X11 fonts | [font2txf](font2txf/README.md), [gentexfont](gentexfont/) | TXF texture fonts |
| Blender geometry | [Blender exporter](blender/) | C source |
| ARM services, DSP presets and sound assets | [AICA constructor](../doc/manual/audio.md#construct-an-audio-project) | Verified firmware bundles, DSP images and previews, multi-unit maps, sound packs and cue IDs |
| WAV or ADPCM audio | [wav2adpcm](wav2adpcm/) | Converted audio samples |
| Instruments and music | [Bank tools](aica-bank-tool/README.md), [sequence tools](aica-sequence-tool/README.md) | Resources for the AICA music system |
| DSP steps and parameters | [DSP tools](aica-dsp-tool/README.md) | AICA DSP program data |

For example, convert a triangulated mesh and validate the two streams before copying them to your project.

```sh
utils/pvr-model-convert/pvr-model-convert model.obj vertices.bin polygons.bin
utils/pvr-model-inspect/pvr-model-inspect vertices.bin polygons.bin
```

The inspector consumes the two raw streams. Use the [Chunk guide](../doc/manual/chunk.md) to load a packed model. For shared texture codebooks and other VQ options see [libVQ](../addons/libVQ/README.md).

## Build and package

| Task | Tools |
| --- | --- |
| Build the cross compiler | [kos-chain](kos-chain/README.md) |
| Configure and link code | [CMake](cmake/), [compiler wrappers](build_wrappers/), [linker scripts](ldscripts/), [symbol exports](genexports/) |
| Embed a file or directory | [bin2c](bin2c/), [bin2o](bin2o/), [genromfs](genromfs/) |
| Convert an ELF | [elf2bin](elf2bin/), [bincnv](bincnv/) |
| Prepare overlays | [kos-overlay](kos-overlay/README.md) |
| Prepare Dreamcast boot files | [scramble](scramble/), [makeip](makeip/) |
| Upload to a running loader | [ipload](ipload/) |
| Prepare or transfer a NAOMI image | [naomibintool](naomibintool/), [naominetboot](naominetboot/) |
| Update source version strings | [version](version/) |

## Shared support

The [host build rules](Makefile.host) and [host headers](host/) let the asset converters use SDK parsers without Dreamcast hardware. The [music client](aica-music-client/README.md) contains shared command handling used by audio applications.

For regression suites, firmware layout checks and repository validation, see [SDK tests](../tests/README.md). Tests that exercise one tool directly stay beside that tool.
