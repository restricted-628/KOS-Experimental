# Host tools

Build [KOSenc](../KOSenc/README.md) for a single command covering all KOSdec libraries.

## Author a resident SAN animation

Build with `gmake`. Provide frames in display order as equal-sized PNG or
BMP images. Use straight RGBA for alpha mode. The tool premultiplies color
and writes a twiddled eight-bit opacity plane. Other modes ignore file alpha.
Use vertex alpha for translucent fades. Playback speed belongs to the game.

```sh
.build/sanenc alpha ANIM.SAN frames/*.png
gmake sanenc-test
```

Modes are `opaque`, `translucent`, `add` and `alpha`. Both dimensions must
be multiples of 16 up to 1024. If either axis is non-power-of-two, the
width must be a multiple of 32 between 32 and 992. Each picture takes
1.5 bytes per pixel plus the optional mask padded to power-of-two axes.
The tool refuses to overwrite an existing file. See the [player example](../libSFD/examples/san.c).

## Import a Layer II audio file

Run `gmake`, then `.build/mp2import input.mp2 new.mp2` to copy supported
frames and remove a recognized trailing metadata block. See the
[MP2 file contract](../libMP2/README.md#file-import).

## Author a TrueMotion 2X movie with Duck audio

From this directory, use a host C compiler and a C++17 compiler:

```sh
make tm2x-tools
.build/dk4enc stereo.s16le audio.dk4
.build/tm2xenc 512 352 frames.yuv audio.dk4 movie.avi
make tm2x-test tm2x-sanitize
```

This experimental **encoder** targets one sequential AVI profile, not every
format the decoder can play. Supply headerless, tightly packed YUV420p (Y, U,
V planes) at 30 fps, with both dimensions multiples of 8 up to 1024. Supply
48 kHz stereo signed 16-bit little-endian PCM, interleaved left then right.
For each picture provide exactly 1,600 stereo frames (6,400 bytes). Trim or
pad before encoding: the tools reject partial blocks and mismatched lengths.
Each independently predicted DK4 block is 1,607 bytes. Use new output paths.

The optional last argument to `tm2xenc` is a soft video byte target per
picture (default 33,100; range 4,096–4,194,304). Raising it can preserve
detail at the cost of more disc traffic. Check the reported peak against
the player's packet buffer. Output must fit a single 32-bit RIFF file.
Check playback and memory on the target; an accepted encode is not a
real-time guarantee.

## SFD muxer

Combine 30 fps MPEG-2 I/P or I/P/B video and 32 kHz stereo ADX with
`python3 sfdmux.py video.m2v music.adx movie.sfd`. The same command works
with MPEG-1 I/P video. Use `--mpeg 1` or `--mpeg 2` to check the codec.
See [SFD authoring and playback](../libSFD/SFD.md) for input limits.

## Tune an MPEG-2 SFD from playback

Use `sfdadapt.py` for a progressive, 30 fps source at the desired output
size and a matching 32 kHz stereo ADX track. The presets target 640×448
and use one B picture between references. Run from this directory with
Python 3.10 or newer and FFmpeg on the path.

```sh
python3 sfdadapt.py prepare opening.m2v opening.adx trial
gmake -C .. media-sfd-640x448 SFD_PROFILE_SECONDS=180 SFD_PICTURE_SLOTS=20 SFD_OIX=1
```

Run the single-movie example with `trial/detail.sfd` as `/cd/wide.sfd`.
Save one complete serial log through `QUEUE PASS`. Set `SFD_PROFILE_SECONDS`
to at least the rounded-up duration. This optional instrumentation uses
four bytes per second and prints after playback. The default is off.
Use the same queue and memory settings for the comparison run.

```sh
python3 sfdadapt.py select trial/detail.m2v trial/light.m2v opening.adx detail.log tuned.sfd
python3 -B test_sfdadapt.py
```

The tool uses the observed skip rate as a measure of playback pressure.
The player attributes skips to the last picture processed during each
service visit. The tool apportions one-second counts across group boundaries.
It keeps the detailed encode unless a group exceeds `--max-skips` (default
3 per second) and the lighter group is smaller. Only complete, matching
closed groups are interchangeable. Use both trials from the same source
and preparation run. The checks cover timing and picture structure and
cannot establish source identity. The existing SFD muxer supplies timestamps
and the original ADX payload. Playback requires no extra metadata.

Use a shorter `prepare --gop` for finer control over brief difficult scenes.
More frequent I pictures can cost detail. Disc stalls and host load can
also cause skips. Compare the final movie against the detail trial for
picture quality, one-field holds, late flips and audio starvation.

## SFD bitrate

Build and run the host tool from the addon directory.

```sh
gmake tools
tools/.build/sfdrate opening.sfd ending.sfd
```

`sfdrate` reads each file once through the SDK demuxer. It reports the
coded dimensions, nominal frame rate, video and per-track audio payload
rates, container overhead and total file traffic. Units are decimal kbit/s
and kB/s. Duration is picture count divided by the MPEG sequence rate.
The peak is a sliding window in coded order covering one nominal second
(30 pictures at 30000/1001 fps), or the entire clip if shorter. Sequence
and GOP headers count toward the following picture. The largest picture
helps identify unusually large bursts.

Use one complete fixed-format MPEG-1 or MPEG-2 SFD program per file.
The estimates include every language and file padding. They exclude seeks, filesystem
traffic and other assets. They assume continuous playback and do not
model read-ahead or timestamp gaps. The tool measures traffic without
decoding pictures or qualifying real-time performance.

## ADX validation

`adxcheck` validates assets against the current libADX admission rules before a
port attempts playback. It reads files without modifying them, decodes/discards
PCM through the existing validation model and checks the complete end record and
actual EOF. A valid header or complete sample count alone is not a passing result.

From the addon directory:

```sh
make tools
tools/.build/adxcheck music.adx voice.adx
make tools-test tools-sanitize
```

A host C compiler and the fork's pinned SH4ZAM headers are required. Python 3 is
needed only for tests. The tool does not require a Dreamcast toolchain or sound
driver. It uses a 4096-byte input buffer and one 32-frame PCM scratch block;
validation time scales with the input and declared sample count.

One JSON object is emitted per input, in command-line order. Fields include:

- `path_bytes`: OS path bytes represented as JSON characters U+0000..U+00FF;
  encode the parsed string as Latin-1 to recover those bytes, then decode with
  the OS filesystem encoding if desired. This also preserves invalid UTF-8 names.
- `status`: `compatible`, `unsupported`, `invalid`, `truncated`, `io_error`, or
  `checker_error` for an unexpected decoder result.
- `compatible`: true only after the full admitted file and EOF pass.
- `declared`: raw first-20-byte fields, or null for shorter input. These fields
  may describe malformed or unsupported input; they are not validated metadata.
- `validated_header`: admitted metadata and optional loop start/end frames and
  byte offsets, or null. End frames are exclusive. A validated header can still
  accompany a failed body/footer, so always check `compatible`.
- `decoded_frames`, `bytes_consumed`, `io_error`: progress and host I/O diagnosis.

Exit status is 0 if all inputs pass, 1 if any input is rejected or unreadable,
and 2 for usage or detected output-write errors. Later inputs are still checked
after a rejection. `--` permits a sole file named `--help`; `-` is an ordinary
filename, not stdin. Shell wildcards can supply an asset batch. Nothing is written
except stdout/stderr; direct JSON output to a different file from the inputs.

Admission currently includes encoding 3, unencrypted versions 3/4/5, mono/stereo, 18-byte channel
blocks, 4-bit residuals and integer rates 1..48000 Hz with cutoff 0..floor(rate/2).
48 kHz is our extension beyond the 44.1 kHz reference profile. See libADX's README
for extension, loop, length and footer restrictions. Unsupported does not mean an
asset is corrupt; it means this library does not yet admit its profile/layout.

This is a host compatibility checker, not a released portable audio decoder,
encoder, converter or proprietary-decoder equivalence test. Its explicit host
math model does not certify SH-4 arithmetic, playback timing, live rate changes
or physical AICA behavior. Archive extraction, WAV export and authoring tools
remain separate work. No proprietary SDK executable or media is distributed.

`default_player_rate_supported` is null until header validation; afterwards it
reports whether the source rate falls within the native player's 8000..48000 Hz
default-output range. It is independent of full-file `compatible` and is not an
audibility or hardware certification. Lower-rate sources require an explicit
in-range output override, which changes pitch and duration.

The separate opt-in `prepare-sfd-test.py` prepares a caller-supplied 360-frame
movie and FFmpeg references for the preserved [libSFD prototype](../libSFD/README.md).
It writes generated media/header files only to the explicit output directory;
keep that directory outside published source. It does not encode SFD or ADX.
