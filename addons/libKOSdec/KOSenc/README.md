# KOSenc

KOSenc builds KOSdec assets on the development computer. The host needs Python 3.9 or later,
GNU Make, native C and C++17 compilers, the SDK dependencies and FFmpeg. Use a trusted FFmpeg
build with the MPEG-1/2 video, MP2, ADX and raw video encoders. Set KOSENC_FFMPEG to its
executable path or use a sibling ffmpeg executable or PATH, in that order. No FFmpeg binary
or host dependency is linked into the game.

## Standalone build

Start at the SDK repository root. No IDE, Dreamcast compiler or sourced SDK environment
is required. On systems where GNU Make is named `make`, use that in place of `gmake`.

~~~sh
git submodule update --init addons/libsh4zam/upstream addons/libLZ4/upstream
cd addons/libKOSdec/KOSenc
gmake
./kosenc --help
gmake test
gmake install PREFIX="$HOME/.local"
export PATH="$HOME/.local/bin:$PATH"
kosenc sfd --help
~~~

Installation is optional. The default prefix is ~/.local. The command in bin links to
the private helpers in libexec/KOSenc. DESTDIR supports staged packaging. FFmpeg stays
external. For a custom BUILD directory, run BUILD/KOSenc/kosenc directly.
The older `gmake kosenc` and `gmake kosenc-test` targets in addons/libKOSdec
still build tools/.build/KOSenc.

## Updating an older checkout

Update external build scripts from `addons/libkosdec` to `addons/libKOSdec`.
Public include and link names are unchanged. Rebuild the affected projects so
their generated dependency files use the new path.

On a case-insensitive volume, ignored build files can leave the directory
displayed in lowercase after a successful Git update. If this happens, stop
builds and run the following from the repository root after updating. It moves
the directory twice to preserve local files. It skips separate directories on
case-sensitive volumes.

~~~sh
(
    cd addons || exit 1
    if [ -d libkosdec ] && [ ! -L libkosdec ] && [ ! -L libKOSdec ] &&
       [ libkosdec -ef libKOSdec ] && [ -f libKOSdec/KOSenc/Makefile ]; then
        tmp=$(mktemp -d .kosdec-rename.XXXXXX) || exit 1
        mv libkosdec "$tmp/media" && mv "$tmp/media" libKOSdec && rmdir "$tmp"
    fi
)
~~~

If both names exist as distinct directories, inspect the older one for local
changes before moving any files. Use the capitalized directory for new builds.

## Examples

From the KOSenc directory run the following commands.

~~~sh
enc=./kosenc
"$enc" --help
"$enc" sfd --help
"$enc" sfd --mpeg 1 --size 320x240 -o intro.sfd intro.mov
"$enc" sfd --mpeg 2 --size 640x448 --kbps 2400 --b-frames 2 -o opening.sfd opening.mov
"$enc" tm2x --audio dialogue.wav -o scene.avi scene.mov
"$enc" kvx --silent -o idle.kvx loop.mov
"$enc" adx --mono --rate 22050 -o voice.adx voice.wav
"$enc" ahx -o line.ahx line.wav
"$enc" mp2 -o track.mp2 track.wav
"$enc" dk3 -o left-right.dk3 effect.wav
"$enc" dk4 -o impact.dk4 impact.wav
"$enc" san --mode alpha -o glow.san glow-00.png glow-01.png
"$enc" afs -o assets.afs intro.sfd glow.san
"$enc" acx -o lines.acx voice.adx line.ahx
~~~

Copy the entire .build/KOSenc directory to relocate the tool. Inputs are local files. Use an
existing output directory on a filesystem with hard links. The tool stages its output
on that volume and rejects existing destinations. Leave room for intermediate files,
including uncompressed PCM and, for KVX and TM2X, the whole raw YUV420 movie.
SFD assembly holds the compressed streams and resulting program in host memory.
The test uses short generated video and noise. It requires FFmpeg lavfi, FFV1 and PNG.

## Asset profiles

| Output | Encoding and game-side requirements |
| --- | --- |
| SFD | Select MPEG-1 I/P (default) or progressive MPEG-2 I/P with 0–2 B pictures between references. One stereo 32 kHz ADX track. MPEG-2 requires the matching KOSdec player. Use the existing sfdmux.py for already encoded elementary streams. |
| TM2X | AVI with Duck DK4 stereo at 48 kHz. |
| KVX | Color at 640×448 with stereo audio, using the SDK KVX encoder. |
| ADX | Stereo or mono, 22050, 32000 (default), 44100 or 48000 Hz. Logical sample count excludes block padding. No authored loops. |
| AHX | Mono 22050 Hz type 0x10 version 6 from 64 kbps MPEG-2 Layer II. Keeps encoder delay. No gapless trimming. |
| MP2 | MPEG-1 Layer II, stereo 44100 Hz, 192 kbps. Whole 1152-sample frames. |
| DK3 / DK4 | Raw 48 kHz stereo blocks of 1216 / 1607 bytes respectively. Each block decodes to 1600 frames. The final block is zero-padded before encoding. Pass block size and channels to libDuck. |
| SAN | Equal-sized PNG or BMP frames in argument order. Modes are opaque, translucent, add and alpha. Supply straight RGBA for alpha. See the [frame constraints](../tools/README.md#author-a-resident-san-animation). |
| AFS / ACX | Pack the supplied files in order. Use the adjacent afs or acx command for lists, extraction and generated indices. Packing does not transcode members. |

All three movie paths fit and pad to the requested rectangle at 30 fps. SFD and TM2X
accept 320×240, 480×336, 640×448 or 640×480. The first audio stream is resampled and
trimmed or padded to the picture duration. Specify --audio FILE to replace it, or
--silent for a silent track. A missing stream otherwise fails the job.

The SFD bitrate is an encoder target. Neither bitrate nor size guarantees real-time
playback. Check the coded-picture limit, workspace and display dimensions against
the actual game. The [SFD player](../libSFD/README.md) documents the supported paths.
