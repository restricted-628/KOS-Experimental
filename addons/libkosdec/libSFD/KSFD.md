# KOSdec progressive MPEG-2 movies

Use the experimental `.ksfd` profile to play progressive MPEG-2 with ADX
through the normal libSFD streaming player. It has its own file marker and
does not claim compatibility with other MPEG-2 movie formats. Existing
`.sfd` playback and raw MPEG-1 entry points keep their original meaning.

## Run the example

From `addons/libkosdec` in an active SDK environment, run

```sh
make media-ksfd BUILD="$PWD/.build"
python3 -B libSFD/tests/queue_fixture.py .build/example --mpeg2 --seconds 4 --video-kbps 2000
```

Place `.build/example/wide.ksfd` at the root of the data track and boot
`.build/media-ksfd.elf`. The example uses 480×336, 30 fps and one stereo
track. Expect 120 pictures and 128,000 stereo frames. The end report
includes displayed and skipped pictures, lag and audio starvation.
Use the ordinary memory profile by default. The same optional
`SFD_OIX` and `SFD_PICTURE_SLOTS` settings as `media-480x336` apply.
Rebuild the headers, libraries and game together.

For 320×240, use the target `media-ksfd-qvga`, add `--qvga` to the
fixture command and boot `media-ksfd-qvga.elf`. The disc filename stays
`wide.ksfd`. To preserve a 640×448 image at this size, scale to 320×224
and pad eight black rows above and below before encoding.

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
python3 tools/ksfd.py clip.m2v clip.adx wide.ksfd
```

The muxer expects one continuous elementary stream and a matching ADX
track. It preserves coded pictures, adds a missing sequence end and can
trim the declared sample count within the last ADX block. It refuses to
overwrite an existing output. It checks framing and size, without
validating every coefficient or predicting real-time performance. Check
the encoder log and budget the largest bursts for your storage device.

## Stream contract

The existing pack and PES framing carries a private stream 2 packet
(`0xbf`) with the nine bytes `KOSdecM2` followed by version byte `0x01`.
It precedes the first video packet. E0 carries video and C0 carries
32 kHz stereo ADX with 18-byte blocks per channel. Each picture starts
a new PES with a 90 kHz timestamp increment of 3,000 ticks. Continuations
omit timestamps. The muxer interleaves audio ahead of video, terminates
the program and pads it to a 2,048-byte sector boundary.

Use the streaming player with the picture profile matching the movie.
The muxer accepts 320×240, 480×336, 640×448 and 640×480. Sizes describe
storage and decoding support. Throughput depends on the material.
The queue example opens `/cd/wide.ksfd`. It borrows the same SH4ZAM
transform, packed YUV queue, PVR upload and ADX clock as standard movies.
AVCast is an optional comparison player and is absent from this link.

The supported coding subset uses 4:2:0 progressive I/P frames, frame
prediction, eight-bit DC precision, linear quantizer scale, normal scan
and the default intra VLC table. Sequence display metadata does not
change the presentation geometry. B-pictures, interlaced video, alternate
scan and alternate intra VLCs require conversion. A raw elementary stream
lacks the profile marker. Use the program player for KSFD playback.

## Compare with a reference decoder

```sh
make -C libSFD ksfd-test FFMPEG=ffmpeg
```

This host test fragments input at the profile marker and across PES
packets, checks ADX byte count and timestamps, compares every decoded
plane with FFmpeg, and tests rejection of an unknown version and an
interlaced sequence. It requires Python 3 and an FFmpeg build with
lavfi and MPEG-2 support. FFmpeg decodes the separate
`wide.m2v` reference created alongside the multiplexed fixture. The Dreamcast example exercises ADX playback.
