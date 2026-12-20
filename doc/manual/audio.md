# AICA and sound

[Manual](../README.md) · [Previous · Networking and communications](network.md) · [Next · Codecs, archives and compression](media.md)

Use a sound effect for a short reusable sample, a stream for a rolling buffer and a port when the application owns voice configuration. Decide who advances playback before starting the first transfer.

| Requirement | Interface | Example |
| --- | --- | --- |
| Trigger a short sample | [SFX manager](../../kernel/arch/dreamcast/include/dc/sound/sfxmgr.h) | [Sound effects](../../examples/dreamcast/sound/sfx) |
| Reserve and configure voices | [Ports](../../kernel/arch/dreamcast/include/dc/sound/port.h), [playback](../../kernel/arch/dreamcast/include/dc/sound/playback.h) | [Reservation](../../examples/dreamcast/sound/port-reservation), [playback](../../examples/dreamcast/sound/port-playback) |
| Refill audio | [Streams](../../kernel/arch/dreamcast/include/dc/sound/stream.h) | [Status](../../examples/dreamcast/sound/stream-status), [multiple streams](../../examples/dreamcast/sound/multi-stream) |
| Delegate refill scheduling | [Stream service](../../kernel/arch/dreamcast/include/dc/sound/stream_service.h) | [Service](../../examples/dreamcast/sound/stream-service) |
| Send samples to wave RAM | [SPU](../../kernel/arch/dreamcast/include/dc/spu.h), [disc transfers](disc.md) | [SPU transfer](../../examples/dreamcast/sound/spu-transfer), [direct AICA](../../examples/dreamcast/cdrom/direct-aica) |
| Inspect channels or program effects | [Observation](../../kernel/arch/dreamcast/include/dc/sound/observation.h), [DSP](../../kernel/arch/dreamcast/include/dc/sound/dsp.h) | [Channels](../../examples/dreamcast/sound/channel-observation), [DSP control](../../examples/dreamcast/sound/dsp-control) |
| Record microphone input | [SIP](../../kernel/arch/dreamcast/include/dc/maple/sip.h) | [Buffered capture](../../examples/dreamcast/maple/sip-buffered) |

## Stream lifecycle

Initialize the stream subsystem, allocate a handle and install a source that can supply the requested format. Validate the configuration before `snd_stream_start_ex()`. With application polling, call `snd_stream_poll_ex()` often enough to maintain the ring. A return of zero includes calls where no refill was necessary. Inspect `snd_stream_get_status()` before blaming the decoder for a silent stream.

For service polling, add the stream to one service. Remove it successfully before taking over polling or destroying the handle. Keep callback state, decoded samples and any outstanding DMA source alive while in use.

| Call | Success | Failure |
| --- | --- | --- |
| `snd_stream_stop_ex(hnd, timeout_ms)` | Clean stop, no pending transfer | Check `errno` and retain outstanding resources |
| `snd_stream_destroy_ex(hnd, timeout_ms)` | Handle released | Stream remains allocated |
| `snd_stream_service_destroy()` | Service destroyed | Service remains valid |

Use a **nonzero** millisecond bound for the two handle calls. A completed upload allows the source transfer to retire. An active AICA voice can still be reading the destination. Reuse wave RAM only when the playback owner has released it.

For stereo PCM16, 1,024 sample frames occupy 4,096 bytes interleaved and 2,048 bytes per channel after separation. At 44,100 frames per second this represents about 23.2 ms of playback. Account for already-consumed frames when budgeting refill time.

## DSP and sequence resources

Initialize and validate the complete DSP program before `snd_dsp_program_load()`. Pass a nonzero millisecond deadline for draining the command queue. A successful load transfers ownership of the work memory to KOS. Check `snd_dsp_get_status()` and the output routing when an effect is silent. Use `snd_dsp_program_clear()` for synchronous removal.

The [sequence resource example](../../examples/dreamcast/sound/sequence-resources) demonstrates bank and sequence setup. Compare it with [live sequence control](../../examples/dreamcast/sound/sequence-live) and [music layers](../../examples/dreamcast/sound/music-layers). Keep the resources referenced by playing voices available through teardown.

## Detailed reference

- [Stream sectors directly to wave RAM](#stream-sectors-directly-to-wave-ram)
- [Stereo PCM16 SQ uploads](#stereo-pcm16-sq-uploads)

## Stream sectors directly to wave RAM

The [GD stream player](../../kernel/arch/dreamcast/include/dc/sound/gdstream.h) accepts whole planar banks of PCM16 little-endian, signed PCM8 or AICA long-stream ADPCM. Each bank stores all sectors for the left channel, then all for the right. Prepare ADPCM predictor continuity across the loop seam. Allocate stream capacity for two banks per channel.

At 44,100 Hz, 16 sectors per PCM16 channel hold 32,768 bytes or 16,384 frames, about 372 ms. A stereo bank occupies 65,536 bytes. This exceeds the minimum 200 ms per half. Use an exact sector-aligned file range or an absolute FAD with the corresponding open call. A range must contain whole banks.

Check `snd_gdstream_get_status()` for asynchronous errors and recoveries. A source wrap can precede audible playback. A missed deadline can cause a restart. Call `snd_gdstream_close()` before stopping the stream subsystem or drive. If close fails, retain the handle and retry. All player calls need thread context.

## Stereo PCM16 SQ uploads

`snd_pcm16_split_sq` now lives in its own source unit so the actual upload
routine can be tested independently of streaming-channel lifecycle code.
Its existing public symbol and signature are unchanged.

The corrected path:

- uses the SQ pointer returned for each channel, rather than an MMU-off mask;
- preserves chronological sample order, including negative PCM16 samples;
- advances tails by mono-channel bytes, not interleaved stereo bytes;
- finishes SQ transfers before releasing mapping ownership;
- limits each G2-locked channel batch to 4 KiB with no heap staging buffer;
- validates both complete destinations before writing, and stops on a failed
  acquisition without releasing a lock it did not acquire.

Each batch makes two bounded passes over the interleaved source block. This
keeps independently located channels valid even on systems with 8 MiB AICA
RAM. The batch bound is a resource/latency limit, not a measured performance
claim. No per-sample validation, memory clobbers, or floating-point math are
introduced. Cache mode and MMU startup policy are unchanged.

Destinations accept AICA offsets or direct physical/P1/P2 AICA addresses.
They must be disjoint, aligned, in range, and owned by the caller. Source
bytes are a multiple of 32; each output consumes half that count. A 16-byte
output tail uses PIO. Zero bytes do nothing. Argument errors set EINVAL;
IRQ calls set EPERM; acquisition failures preserve the SQ error. The legacy
void signature cannot return status directly, and a later failure may leave
a prefix or one channel uploaded. Playback synchronization is the caller's
responsibility: stereo publication is not atomic.
