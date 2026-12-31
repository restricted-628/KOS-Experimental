# Codecs, archives and compression

[Manual](../README.md) · [Previous · AICA and sound](audio.md) · [Next · Video and the PVR driver](video.md)

Start with the container, then choose a codec and finally the playback owner. An archive reader supplies bytes. A decoder converts them. A player may also own a clock, buffers and device submissions.

## Encode on the host

Build [KOSenc](../../addons/libKOSdec/KOSenc/README.md) with
`gmake -C addons/libKOSdec/KOSenc`. Run `addons/libKOSdec/KOSenc/kosenc --help`
to list the audio, animation, movie and archive outputs. Use `sfd --mpeg 1` or
`sfd --mpeg 2` for the same SFD container. The encoder runs independently of the IDE.

## Select a component

| Input or job | Library | Output or responsibility |
| --- | --- | --- |
| Named or numbered data | [AFS](../../addons/libKOSdec/libAFS/README.md) | Bounded member reads, partitions and overlays |
| Ordinal data | [ACX](../../addons/libKOSdec/libACX/README.md) | Member lookup, extraction and packing |
| ADX music | [ADX](../../addons/libKOSdec/libADX/README.md) | Incremental decoding, looping and player control |
| Mono AHX or MPEG audio | [AHX](../../addons/libKOSdec/libAHX/README.md), [MP2](../../addons/libKOSdec/libMP2/README.md) | Incremental PCM16 output |
| Duck audio | [Duck](../../addons/libKOSdec/libDuck/README.md) | DK3 stereo or DK4 mono/stereo to PCM16 |
| Movie with optional ADX | [SFD](../../addons/libKOSdec/libSFD/README.md) | Video decoding, presentation and optional synchronized audio |
| TrueMotion 2X AVI | [TM2X](../../addons/libKOSdec/libTM2X/README.md) | Video and optional Duck audio, disc or AFS input |
| Experimental KVX movie | [KVX](../../addons/libKOSdec/libKVX/README.md) | VQ video, bounded LZ4 blocks and Yamaha ADPCM |
| Compressed data | [LZ4](../../addons/libLZ4/README.md) | Block, Frame and [seekable file or AFS member reads](../../addons/libLZ4/README.md#seekable-assets) |

Build the selected [KOSdec components](../../addons/libKOSdec/README.md) explicitly. The default component target builds ADX. Check the selected component's Makefile for its libraries and include path. The [kernel ADX API](../../kernel/arch/dreamcast/include/dc/sound/adx.h) and the KOSdec player have separate interfaces.

## Kernel ADX decoder

Use `snd_adx_init()` and `snd_adx_decode()` for allocation-free memory decoding. The kernel decoder accepts unencrypted versions 3 and 5, encoding 3, mono or stereo, 18-byte blocks, four-bit residuals and rates up to 48 kHz. The cutoff must be positive and below half the sample rate. For version 4 or loop handling check the [KOSdec format table](../../addons/libKOSdec/libADX/FORMATS.md).

Coefficients truncate toward zero at setup. Version 3 floors each Q12 history product separately. Version 5 floors their sum. Prediction plus scaled residual saturates to signed PCM16. The caller advances input and output according to the result. `SND_ADX_NEED_INPUT` requests more bytes, `SND_ADX_NEED_OUTPUT` requires room for a block group and `SND_ADX_MORE` means the work budget was reached. No voice starts automatically.

## Read a texture archive inside AFS

Open the archive with `kosdec_afs_open()`. Select the member by stable numeric ID with `kosdec_afs_get()` or by exact name with `kosdec_afs_find()`. Restrict the texture reader to that member. A request for 64 bytes at offset 992 in a 1,024-byte member can supply only 32 bytes. Reject an incomplete texture record instead of continuing into the next member.

Open [PVM](textures.md) with `pvr_txr_archive_open()` and resolve a texture by ID. The AFS member ID and the PVM texture ID are independent. Retain the backing data through the last read and keep upload storage until transfer completion. Allocate from the chosen destination layout, since compressed and expanded byte counts can differ.

## Bound a playback pipeline

Budget compressed input, decoder scratch, output surfaces and device queues separately. Stop admitting reads before closing a movie. Drain input callbacks, decoder jobs, pending [audio](audio.md) transfers and [rendering](video.md) users before recycling shared storage. For an intermittent stall, record the last member offset, decoded frame, audio refill and completed render ticket separately.
