# KOSdec

See [KOSenc](KOSenc/README.md) to author audio, movies, animations and archives on the host.

KOSdec groups independently linkable Dreamcast media components:

- [libADX](libADX/README.md): ADX codec and Dreamcast middleware for KOS Experimental.
- [libSFD](libSFD/README.md): managed movie input, video decoding and presentation, with optional synchronized ADX playback.
- [libDuck](libDuck/README.md): standalone DK3 stereo and DK4 mono/stereo ADPCM to PCM16.
- [libTM2X](libTM2X/README.md): Duck TrueMotion 2X AVI, with optional libDuck audio, asynchronous direct ISO/AFS input and PVR/AICA playback.
- [libKVX](libKVX/README.md): experimental KOS Video (KVX), with two-level VQ, bounded LZ4 blocks and native Yamaha ADPCM.
- [libAHX](libAHX/README.md): incremental mono AHX decoding and streaming PCM16.
- `libMP2`: [MPEG-1 Audio Layer II](libMP2/README.md) to PCM16, with incremental input.
- [libAFS](libAFS/README.md): bounded archive reader, resident partition lookup, sparse overlays and host authoring.
- [libACX](libACX/README.md): ordinal archive reader with host-generated indices, packing and extraction.
- [Host tools](tools/README.md) include ADX inspection, MP2 import and SAN, TM2X and DK4 authoring.

libADX provides incremental float decoding, repeat and release,
buffered file and direct-disc input, ACX/AFS lookup, stream joints, and a
fiber-fed player. Checked playback is qualified for the profiles in the
[libADX guide](libADX/README.md); stock KOS integration and retail device
behavior remain unverified.

See [Copyright and licenses](PROVENANCE.md) for contributor and dependency notices.

## Build the complete set

After sourcing the fork environment, run `gmake codecs` in this directory
to build all nine SH-4 libraries. To stage matching headers and archives
for a game, run `gmake codecs-install PREFIX=/absolute/path/to/addons`.
Use a fresh destination and rebuild consumers, including any program that
embeds an ACX archive handle. The default target still builds ADX alone.
Host programs are built separately.

## Build the current component

Initialize the fork's pinned SH4ZAM submodule and source the isolated checkout's
KOS build environment, then run from this directory:

```sh
make sh4
make test
make sanitize
make install PREFIX=/path/to/isolated/addons
```

For KVX, use `make kvx` for the SH-4 library or `make kvx-host kvx-test`
for the host tools and tests. `make kvx-example kvx-banked` builds the
interleaved and direct-audio examples. See [libKVX](libKVX/README.md)
for LZ4 requirements, repacking and playback.

SH-4 builds default to `-O2`. GCC builds the MPEG and TM2X picture decoders
at `-O3`. The MPEG decoder uses `-mbranch-cost=1`. The MPEG decoder and ADX
predictor each limit loop unrolling to two iterations. An explicit
`SH_CFLAGS` replaces these optimization defaults. Keep strict floating-point
options, including disabled contraction. ADX requests FMAC explicitly.
Use a fresh build directory when comparing flags. For example, to omit
SH4ZAM debug assertions in a release build while retaining per-file tuning:

```sh
make -C libSFD sh4 BUILD=.build/release SH_CC='kos-cc -DNDEBUG'
```

For TrueMotion, use `make tm2x`, `make tm2x-test tm2x-sanitize`,
`make tm2x-examples` and `make tm2x-install PREFIX=/path/to/addons`.
The bundle includes libDuck and libAFS. For audio alone use `make duck`,
`make duck-test duck-sanitize` and `make duck-install PREFIX=/path/to/addons`.
The default targets still build ADX.

Use `make tools` and `tools/.build/adxcheck FILE...` to validate a port's standalone
ADX assets against the current decoder before target playback. See
[`tools/README.md`](tools/README.md) for JSON results and validation limits.

For Dreamcast-era archives, the opt-in [libAFS component](libAFS/README.md)
provides bounded ordinal and name lookup, resident partitions and sparse overlays.
`make -C libAFS host` builds the `afs` command for inspecting, extracting,
packing and repacking archives, including authoring from ordered file lists.

The independent [libACX component](libACX/README.md) provides bounded ordinal
access and a host tool for ordered packing, listing and extraction. Build it with
`make -C libACX host`.

The SH-4 archive is `libADX/.build/sh4/libADX.a`. Installed consumers include
`<kosdec/adx.h>`, `<kosdec/adx_memory.h>`, `<kosdec/adx_stream.h>` or
`<kosdec/adx_file.h>`; buffered PCM uses `<kosdec/adx_pipe.h>`, cross-thread controls use
`<kosdec/adx_service.h>`, audio playback uses `<kosdec/adx_player.h>`, sequences use `<kosdec/adx_sequence.h>`, direct disc uses `<kosdec/adx_disc.h>` and indexed inputs use `<kosdec/adx_index.h>`. Link `-lADX` using the destination's include/library paths.
The codec/memory/stream objects have no SFD, audio-device, file-service or
scheduler dependency. The optional file and disc objects pull in only their respective transport APIs.
A native fiber/disc decode exerciser is available in `libADX/examples`; it is
separate from the archive and requires the fork's configured fiber provider.
An optional `make -C libADX audio-example` target demonstrates the public player
API with direct-disc input. Read its one-start, retained-sound and stereo-split
limits before integrating a port. The player never initializes global sound.
Host archives are test-only primitive emulation and are never installed.
No aggregate addon build defaults are changed.

See [libADX's contract](libADX/README.md) before using it. The public API is
experimental, namespaced `kosdec_adx_*`, and is not a legacy ABI replacement.

The opt-in [libSFD player](libSFD/README.md) builds independently with
`make -C libSFD sh4`; it does not change the ADX-first default targets.

The opt-in [libAHX decoder](libAHX/README.md) builds with
`make -C libAHX sh4`. FIPR synthesis is the default and
`AHX_SYNTH=fmac` selects ordered FMAC.

## Cutscenes, music and dialogue

From this directory, with the KOS environment loaded, use `gmake media` for
libADX, libAHX and libSFD. `gmake media-install PREFIX=/path/to/addons`
stages matching headers and archives. Rebuild all consumers together because
the PCM pipe embedded in the service and player has grown. Link the application
with `-lSFD -lAHX -lADX`. Standalone decoder builds remain independent.

[The Dreamcast example](libSFD/tests/media_group.c) gives a cutscene
exclusive use of streaming audio. It drains and destroys the movie before
starting background music. Once the ADX player is running, one AHX voice
plays over it. The movie keeps its own selected ADX track, audio clock and
presentation queue. Do not register another player for that track.

By default the example loads the files into memory before playback. For disc streaming,
feed each decoder from a bounded buffer and return WAIT or AGAIN on a cache
miss. Keep drive submissions and blocking reads off the shared executor.

1. Initialize sound and the movie system on one ordinary owner thread.
   Register one `kosdec_adx_worker` per concurrent music or voice player
   on the game's single executor before starting it. A game using
   `pvr_game_open` can register these workers in its `register_jobs` callback.
2. Initialize the music player with `kosdec_adx_player_init`. For each
   voice, start an independent AHX stream, then use `kosdec_ahx_player_init`
   from `<kosdec/ahx_player.h>`. Bind each player to its own worker with
   `kosdec_adx_player_bind_worker`, using the same stack as its registration.
   Add the players to a `kosdec_adx_group`. Start the executor before use. Each player owns its PCM queue, controls and source lifetime.
3. Start the movie source. For CPU picture output, give a
   `kosdec_sfd_auto` containing the initialized system and playback to
   `kosdec_adx_auto_start` with `kosdec_sfd_auto_playback`. Use
   `kosdec_adx_auto_call` for picture pulls, releases and status. Stop
   and join the service before destroying the movie. A PVR application
   that drives its own presentation passes can continue using
   `kosdec_sfd_system_service_playback` on its render owner instead.
4. After successful movie destruction, reuse the stopped service for
   the music and voice group. Send start and control commands through
   `kosdec_adx_auto_call`. The game can sleep between commands. Start
   dialogue when needed, then stop and join the service before taking
   back the players.

### Automatic service

Include `<kosdec/adx_auto.h>` for music or `<kosdec/sfd_auto.h>` for
movies. Keep a zero-initialized service and its context at stable addresses.
The VBlank interrupt counts fields and signals a joinable KOS thread with a
32 KiB stack. This thread owns the timers, player calls and device work.
The group's registered decoder jobs still run on the shared executor.
Movie service runs its own demux, audio and picture work on the media thread.
Each timer visit can advance work without adding a field to either clock.
The example requests a 2 ms timeout. Set it to zero for field-only visits
when the buffers and input can tolerate the longer interval.

```c
struct kosdec_adx_auto service = {0};
struct kosdec_adx_auto_status status;
if (kosdec_adx_auto_start(&service, kosdec_adx_auto_group, &group, 2) < 0)
    return -1;
int rc = kosdec_adx_auto_call(&service, start_music, &music, &status);
```

Here `start_music` is a game callback with signature `int start_music(void *)`.
A call waits for that command and returns its result. Check `status.first_error`
for a separate background failure. The worker keeps servicing other slots.
Request a snapshot with a null command. All callbacks must return promptly.
Never call the service recursively, wait for the game thread, or drive the
same objects from a second scheduler. If startup succeeded, always call
`kosdec_adx_auto_stop(&service, &status)` from the starting thread, including
after command failure. Keep storage alive until it succeeds. Joining returns
ownership and leaves player stop, removal and device retirement to the caller.

A source reaching SOURCE_END has supplied its PCM to the output. The device
may still be playing it. After a successful source release, another voice of
the same format can use `kosdec_ahx_player_bind` on the existing player.
On shutdown, destroy the movie, stop the group and remove the players before
shutting down the executor. Keep failed stops and their storage alive for retry.
Retire outstanding provider requests and device leases separately.

### Reproduce the checks

`gmake media-test` runs the host codec, player, group and movie checks.
For synchronized playback tests, prepare a synthetic six-picture MPEG-1
elementary stream as described in [libSFD](libSFD/README.md). Use absolute
paths for the fixture directory.

```sh
python3 libSFD/tests/av_fixture.py clip.m1v "$PWD/.build/av" --stereo-music
python3 libSFD/tests/av_fixture.py clip.m1v "$PWD/.build/av/tail" --audio-frames 5003
gmake media-test AV_FIXTURES="$PWD/.build/av"
gmake media-example
mkdcdisc -N -e .build/media/media-group.elf -f .build/av/av.sfd -f .build/av/stereo/av.adx -o .build/media/media.cdi
```

Use the top-level `av.adx` in place of `stereo/av.adx` to test mono music.
The probe checks six pictures in order and 22,051 movie audio frames, then
22,051 ADX frames and 11,025 samples from one silent synthetic voice.
The game thread sleeps 80 ms between music observations. A separate
clock check compares delivered VBlanks against compatibility ticks across
timer visits. The probe checks player starvation and software shutdown, prints
`MEDIA PASS` and waits. It does not draw pictures or measure speaker output.

To exercise alternate movie audio, add `--alternate-track` to the first
fixture command. Build with `gmake media-example media_flags=-DMEDIA_TRACK=1`
and package `tracks/av.sfd` in place of the original movie. Its second
track carries 16,001 frames of 32 kHz stereo audio. The first track is
still present. The probe checks channel count, rate and played frame count.

For direct ISO9660 movie input build with
`gmake media-example media_flags="-DMEDIA_TRACK=1 -DMEDIA_DISC=1"` and the
same two-track image layout. This path uses a 32 KiB staging buffer, a
32 KiB player input queue and the asynchronous disc adapter. It requires
a direct mount and a contiguous movie. Music remains memory-backed.

### Choose a movie bitrate

Start a 480×336, 30000/1001 fps MPEG-1 encode at **2,000 kbit/s** with a
2,200 kbit/s VBV maximum, a 40 KiB encoder buffer, I/P pictures and a
15-picture GOP. Use this as a starting point for profiling. The image
content, frame rate, rendering work and competing streams all affect
decode time. A target average alone allows much larger bursts.

For FFmpeg, apply these video options to the 480×336 input at that frame
rate. The buffer capacity and initial occupancy are in bits.

```sh
-c:v mpeg1video -bf 0 -g 15 -b:v 2000k -maxrate:v 2200k -bufsize:v 327680 -rc_init_occupancy 163840
```

A 32 kHz stereo ADX track uses 288 kbit/s of coded audio. A file with
two languages carries both tracks even when only one is audible. At
2,000 kbit/s video, budget about 322 kB/s before container overhead.
The encoder VBV setting is separate from the player's coded buffer.
Measure your finished file with [sfdrate](tools/README.md#sfd-bitrate)
and test the busiest scenes on your target.

For 640×480 at 30 fps, try 3,200 kbit/s with a 3,400 kbit/s VBV maximum
and the same GOP and buffer settings. Compare against the 3,500 kbit/s
stress fixture below. With two stereo tracks, budget about 472 and
510 kB/s respectively before container overhead. Check picture skips and
flip timing as well as disc bandwidth.

### Profile one or two movies

[The queued PVR example](libSFD/examples/video/queue.c) runs a direct
disc movie with two switchable ADX languages on one media thread while
the game owns the scene. The stress build adds a silent memory-backed
inset. See [movie queues and audio controls](libSFD/README.md#separate-media-and-render-owners)
for the ownership and buffering rules.

For one stereo ADX track with MPEG-1 or progressive MPEG-2, use the
[SFD example and muxer](libSFD/SFD.md). Build it with `make media-sfd`.

Rebuild the kernel and media libraries together for the PVR display
gate, YUV row uploads and cooperative gain and pan changes. From this directory use
Python 3 and an FFmpeg build with lavfi and MPEG-1 encoding. For 320×240
at exactly 30 fps, boot `.build/media-qvga.elf` with the generated
`qvga/wide.sfd` as `/cd/wide.sfd`.

```sh
gmake media-qvga BUILD="$PWD/.build"
python3 -B libSFD/tests/queue_fixture.py "$PWD/.build/qvga" --qvga --seconds 60 \
    --video-kbps 1200 --max-video-kbps 1400 --vbv-kib 24
```

For a 640×448 source with busy motion, try encoding at 480×336 and
30 fps. At a fixed bitrate, this gives the encoder about 78% more bits
per pixel. The player uses a 315 KiB strided texture and bilinear filtering
to scale back to 640×448, centered on a 640×480 screen. The 30 fps build
expects a 3,000-tick picture interval. Boot `.build/media-480x336.elf`
with `scaled336/wide.sfd` at the disc root.

```sh
gmake media-480x336 BUILD="$PWD/.build"
python3 -B libSFD/tests/queue_fixture.py "$PWD/.build/scaled336" --480x336 --seconds 6 \
    --video-kbps 2100 --max-video-kbps 2250 --vbv-kib 40
```

Compare decoded frames against the original around motion and transitions.
A movie can meet every display deadline while losing detail during encoding.
Measure peak bitrate, skipped and replaced pictures, flip lag and audio
starvation on the intended player before selecting a preset.

For short bursts of detail, try giving the decoder room to prepare more
pictures before the burst. For example, add `SFD_PICTURE_SLOTS=12` to
the `gmake media-480x336` command. The default is five. Each additional
480×336 slot costs 241,920 bytes plus metadata in main RAM. The example
prints the measured playback and queue sizes at startup. The three upload
slots, the audio deadlines, the inset and VRAM use stay the same.

The single-movie examples also offer a standalone OIX build. For example,
`gmake media-480x336 SFD_OIX=1 BUILD="$PWD/.build"` writes
`.build/media-480x336-oix.elf`. Use the same disc files as the ordinary
build. On AMX4 the alternate cache index covers the decoder state in an
8 KiB-aligned allocation. The three YUV pictures stay in ordinary playback
memory along with the coded input. The MMU stays off. Count the
rounded decoder allocation printed at startup separately from playback
and upload memory. OIX changes cache placement, leaving the encoded
picture and the PVR sampling settings unchanged.

Use the ordinary build for a game with its own MMU or cache policy,
the two-movie stress example, or an emulator boot that reports zero
memory-controller registers. The OIX build requires exclusive startup
and a supported memory profile. It reports the admission result and
registers before starting the video and refuses unsupported layouts.

For AMX3, compare the default 4 KiB pages with resident 64 KiB or 1 MiB
pages using the same movie. Set `SFD_OIX_PAGE_KIB=64` or
`SFD_OIX_PAGE_KIB=1024` alongside `SFD_OIX=1`. The resulting ELF names
end in `-oix-64k.elf` and `-oix-1024k.elf`. Use the startup log for the
actual mapping count and rounded allocation. AMX2 and AMX4 use the direct alias
and leave translation disabled regardless of this setting.

Compare the same movie with both settings. Extra slots help only when the
decoder has time to fill them. If it falls behind for a long stretch,
reduce the sustained video bitrate or the picture size. Inspect both sides
of scene changes, especially if keyframes repeatedly lose detail.

For native 640×448 at 30 fps, boot `.build/media-640x448.elf` with
`native448/wide.sfd` at the disc root. The player centers the picture on
640×480 with 16 black lines above and below. The single strided texture
uses 560 KiB of VRAM and takes 420 KiB of YUV420 input per frame. The
media thread packs that input directly into a queue slot. The renderer
keeps the slot on loan through upload completion. At 32 kHz the
[player](libSFD/examples/video/queue.c) can prepare pictures up to 150 ms
ahead in its three slots. Each flip waits for its audio timestamp at VBlank.

```sh
gmake media-640x448 BUILD="$PWD/.build"
python3 -B libSFD/tests/queue_fixture.py "$PWD/.build/native448" --640x448 --seconds 12 \
    --video-kbps 1300 --max-video-kbps 1650 --vbv-kib 40
```

For native 640×480 at exactly 30 fps, boot `.build/media-640x480.elf`
with `vga/wide.sfd` at the disc root. The resolution flag selects the
encoded picture size and does not require a VGA cable. This is a stress
fixture. Measure the intended scenes and storage device before choosing
a production bitrate.

```sh
gmake media-640x480 BUILD="$PWD/.build"
python3 -B libSFD/tests/queue_fixture.py "$PWD/.build/vga" --vga --seconds 60 \
    --video-kbps 3500 --max-video-kbps 3700 --vbv-kib 40 --grain 6
```

For 480×336 at 30000/1001 fps, build the single and stress examples.

```sh
gmake media-single media-queue BUILD="$PWD/.build"
python3 -B libSFD/tests/queue_fixture.py "$PWD/.build/queue" --seconds 12 \
    --video-kbps 2000 --max-video-kbps 2200 --vbv-kib 40
```

Boot `.build/media-single.elf` with `wide.sfd` at the disc root. Use a
contiguous ISO9660 extent. The example requires the retained audio backend
and PVR YUV420 conversion. It changes gain and pan, switches languages
twice and overlaps the next upload with the previous display wait.
All sizes use an ordered three-slot queue. On a 60 Hz display the single
30 fps examples prepare scenes up to 50 ms ahead at 32 kHz, or 150 ms
for both builds that display at 640×448. The PVR holds the flip until
the sampled audio clock reaches the picture deadline. It prefers two fields
per picture and allows one-field catch-up at 12 ms of lag. The 30000/1001
fps single and stress builds keep ordinary queue timing.

For the stress test, boot `.build/media-queue.elf` with both `wide.sfd`
and `small.sfd`. It also pauses the main movie and stalls the renderer
while holding a picture. For a longer run use `--seconds 60` and rebuild
the image. Omitting the rate flags selects the original 2,500 kbit/s
average without a VBV maximum. Regenerate older fixtures before comparing
runs so each picture has its own packet timestamp.

`QUEUE PASS` checks source length, zero committed underrun silence, control
acknowledgement, picture accounting and teardown. Inspect decoded, skipped,
uploaded and superseded counts separately. The display callback records
the latest published audio position at each PVR flip. The renderer
matches the ticket ID and compares that position with the main picture
PTS. The late count includes scenes at least one main picture interval
behind. Mean lag counts an early scene as zero delay.

The field counts show how many intervals between consecutive flips
lasted one, two or more VBlanks. At 30 fps on a 60 Hz display, steady
playback normally holds a picture for two VBlanks. Check this distribution
even if every picture was uploaded. Inset-only updates also count as
scene flips. The single-movie examples sleep on the picture queue.
The inset example checks both queues independently.
To try early publication on VBlank without a display gate, add
`SFD_VBLANK_LEAD=256` to the build command (8 ms at 32 kHz). A nonzero
value overrides the 30 fps pacing policy. Check the reported
early count and peak lead as well. The sample can be older than scanout.
Adaptive decoding can skip dependent pictures until the next keyframe.
A pass alone does not establish full-rate video or audible synchronization.

### Isolate SH-4 picture decoding

For 320×240 at 30 fps, stress the coefficient decoder with seeded grain.
An encoder may fall well short of its target on a simple test pattern.
Check the measured video rate separately from the total disc bandwidth.

```sh
gmake -C libSFD decode-bench-qvga BUILD="$PWD/.build/sfd"
python3 -B libSFD/tests/queue_fixture.py "$PWD/.build/rate" --qvga --seconds 12 \
    --video-kbps 3000 --max-video-kbps 3200 --vbv-kib 40 --grain 6
```

Boot `.build/sfd/sh4/decode-bench-qvga.elf` with `.build/rate/wide.sfd`
as `/cd/wide.sfd`. Use the same file with `media-qvga.elf` for end-to-end
playback. Both 30 fps examples reserve 50 ms for adaptive recovery, separate
from the optional VBlank lead. For 480×336 use
`gmake -C libSFD decode-bench-elf BUILD="$PWD/.build/sfd"` and boot
`.build/sfd/sh4/decode-bench.elf` with the 480×336 file.

For native 640×480 use
`gmake -C libSFD decode-bench-640x480 BUILD="$PWD/.build/sfd"`. Boot
`.build/sfd/sh4/decode-bench-640x480.elf` with the `--vga` fixture
generated above, changing `--seconds 60` to `--seconds 12`.

For native 640×448 use
`gmake -C libSFD decode-bench-640x448 BUILD="$PWD/.build/sfd"`. Boot
`.build/sfd/sh4/decode-bench-640x448.elf` with a short 640×448 SFD
as `/cd/wide.sfd`. Start the excerpt at a sequence header followed by
an I picture. Include at least 92 pictures so the decoder can release
the first 90 before the end of input. Test a busy shot as well as the
opening seconds. Similar bitrate and size can hide large differences
in motion prediction and the number of coded blocks.

The benchmark loads the entire file into RAM. Use a short excerpt or a
12-second synthetic fixture. It compares the integer IDCT and predicted
pixels with the float implementation on 4,096 blocks and checks that
the caller's matrix survives. It then times demultiplexing, packet admission
and decoding for the first 90 pictures. Add the three microsecond totals
and divide by 90 for the mean per picture. Compare runs on the same target
with the same fixture. Disc I/O, sound, texture uploads and display are
outside this measurement. Use the two-movie example for those costs.

### Optional overlapping audio

For a game that deliberately keeps independent sound active during video,
include `<kosdec/sfd_audio_group.h>` and use the following on the movie owner.

```c
struct kosdec_adx_group_result audio;
int movie_error = kosdec_sfd_system_service_group(&system, movie, &group, 3, &audio);
```

The call runs one full group pass and one movie pass. Inspect `movie_error`
and `audio.first_error` separately. `audio.failed` identifies affected group
slots. During long pictures, the decoder checks every eight macroblocks and
visits live outputs when the requested interval in milliseconds has elapsed.
The interval is a polling threshold. It cannot guarantee a deadline during a
blocking provider or device operation. Continue servicing while rendering
is delayed. Between full passes, use `kosdec_adx_group_service_output` and
`kosdec_sfd_system_service_audio` on the same owner. Without a movie, run
`kosdec_adx_group_poll` with the group's capacity as the budget.

The separate `gmake media-stress` target overlaps a movie, an independent
music stream and two voices. This probes scheduling limits. It can underrun
and does not establish a supported stream count or a playback budget.
