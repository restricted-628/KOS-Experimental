# SFD movies with MPEG-1 or MPEG-2 video

Package either codec as `.sfd` with stereo ADX. The same executable plays
both. The streaming player reads the video profile from the program
stream. The experimental MPEG-2 path uses a KOSdec marker and does not
imply support for third-party MPEG-2 containers. Existing MPEG-1 SFD
files and raw MPEG-1 entry points keep their original meaning.

## Run the example

From `addons/libkosdec` in an active SDK environment, run

```sh
make media-sfd BUILD="$PWD/.build"
python3 -B libSFD/tests/queue_fixture.py .build/example --mpeg2 --seconds 4 --video-kbps 2000
```

Use `--mpeg1` instead of `--mpeg2` for the same example with MPEG-1.
Add `--b-frames 1` or `--b-frames 2` to the MPEG-2 fixture command to
exercise reordering. The default is zero.
Place `.build/example/wide.sfd` at the root of the data track and boot
`.build/media-sfd.elf`. The example uses 480×336, 30 fps and one stereo
track. Expect 120 pictures and 128,000 stereo frames. The end report
includes displayed and skipped pictures, lag and audio starvation.
Use the ordinary memory profile by default. The same optional
`SFD_OIX` and `SFD_PICTURE_SLOTS` settings as `media-480x336` apply.
Rebuild the headers, libraries and game together.

For 320×240, use the target `media-sfd-qvga`, add `--qvga` to the
fixture command and boot `media-sfd-qvga.elf`. The disc filename stays
`wide.sfd`. To preserve a 640×448 image at this size, scale to 320×224
and pad eight black rows above and below before encoding.

For native 640×448 at 30 fps, build `media-sfd-640x448` and use
`--640x448` with either fixture codec. The player presents the full image
at 1:1 with 16 black rows above and below. It uses one 640-pixel stride
and point sampling. Each decoded picture costs 420 KiB before metadata.
Use `SFD_PICTURE_SLOTS` to budget main RAM for short bursts. A longer
queue cannot compensate for sustained decode times above 33.3 ms.

`QUEUE PASS` indicates that playback completed and audio accounting
passed. Check `displayed`, `skips`, `superseded`, `starved` and the lag
report separately. A long high-motion scene can exhaust the decoded
picture queue even if the short synthetic fixture runs at full speed.

## Package your own material

Start from a progressive 30 fps source with synchronized stereo sound.
For a four-second 480×336 example, use

```sh
ffmpeg -i input.mov -an -vf scale=480:336:flags=lanczos -frames:v 120 \
    -pix_fmt yuv420p -c:v mpeg2video -bf 0 -g 15 -b:v 2000k -f mpeg2video clip.m2v
ffmpeg -i input.mov -vn -t 4 -ac 2 -ar 32000 -c:a adpcm_adx -f adx clip.adx
python3 tools/sfdmux.py --mpeg 2 clip.m2v clip.adx wide.sfd
```

For MPEG-1, change both `mpeg2video` arguments to `mpeg1video`, use
`clip.m1v` and pass `--mpeg 1` to the same muxer. Omit `--mpeg` to detect
the input codec. The option checks an existing encode. It never transcodes.

For MPEG-2 with B pictures, change `-bf 0` to `-bf 1` or `-bf 2`.
Keep the frame rate, ADX file and mux command the same. The muxer
selects the stream profile from the picture types. The MPEG-1 mux path
still accepts I/P input. Existing MPEG-1 SFD playback supports I/P/B.

The muxer expects one continuous elementary stream and a matching ADX
track. It preserves coded pictures, adds a missing sequence end and can
trim the declared sample count within the last ADX block. It refuses to
overwrite an existing output. It checks framing and size, without
validating every coefficient or predicting real-time performance. Check
the encoder log and budget the largest bursts for your storage device.

## Stream contract

MPEG-1 keeps the original SFD marker. For MPEG-2, the existing pack and
PES framing carries a private stream 2 packet
(`0xbf`) containing the eight bytes `KOSdecM2` followed by `0x01` for I/P
or `0x02` for I/P/B. The marker precedes the first video packet. E0
carries video and C0 carries 32 kHz stereo ADX with 18-byte blocks per
channel. Each picture starts a new PES. Presentation timestamps advance
by 3,000 ticks in display order. For I/P/B, decode timestamps advance
in coded order from −3,000 ticks modulo 2³³ so the first displayed
picture and audio both start at zero. Continuations omit timestamps. The muxer interleaves audio ahead of video, terminates
the program and pads it to a 2,048-byte sector boundary.

Use the streaming player with the picture profile matching the movie.
The muxer accepts 320×240, 480×336, 640×448 and 640×480. Sizes describe
storage and decoding support. Throughput depends on the material.
The queue example opens `/cd/wide.sfd`. It borrows the same SH4ZAM
transform, packed YUV queue, PVR upload and ADX clock as standard movies.
AVCast is an optional comparison player and is absent from this link.

The decoder holds both references through their intervening B pictures.
Managed adaptive playback can skip a late B picture without abandoning
the reference chain. The explicit player cutoff API keeps its existing
recovery rules. B pictures can reduce file size but add prediction work.
For zero motion, a B macroblock with one reference uses the same aligned
copy as a P macroblock. A B macroblock with two stationary references
averages both directly into the output. Moving blocks still interpolate
before averaging. Compare displayed pictures, lag and skips at a fixed
bitrate before choosing a B-picture interval.

The supported MPEG-2 subset uses progressive 4:2:0 I/P/B frames, frame
prediction, eight-bit DC precision, linear quantizer scale, normal scan
and the default intra VLC table. Sequence display metadata does not
change the presentation geometry. Interlaced video, alternate
scan and alternate intra VLCs require conversion. A raw elementary stream
lacks the profile marker. Use the program player for MPEG-2 playback.

## Compare with a reference decoder

```sh
make -C libSFD sfd-video-test FFMPEG=ffmpeg
```

The host test runs both codecs. It fragments input at the profile marker
and across PES packets, checks ADX byte count and timestamps, compares every decoded
plane with FFmpeg, and forces a late I/P/B clock to check that references
survive skips. One-slot and four-slot presenters exercise both release
orders for shared references and verify queued pixels after a full-queue
retry. The test rejects a wrong profile, invalid backward motion range,
unknown version and interlaced sequence. It requires Python 3 and an FFmpeg build with
lavfi, MPEG-1 and MPEG-2 support. FFmpeg decodes each separate
`wide.m1v` or `wide.m2v` reference created alongside the multiplexed fixture.
The Dreamcast example exercises ADX playback.
