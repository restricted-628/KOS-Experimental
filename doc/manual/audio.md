# AICA and sound

[Manual](../README.md) · [Previous · Networking and communications](network.md) · [Next · Codecs, archives and compression](media.md)

Use a sound effect for a short reusable sample, a stream for a rolling buffer and a port when the application owns voice configuration. Decide who advances playback before starting the first transfer.

| Requirement | Interface | Example |
| --- | --- | --- |
| Build firmware, effects and assets | [AICA constructor](#construct-an-audio-project) | [Two synchronized stems](../../examples/dreamcast/sound/sound-project) |
| Mix software voices | [libSND](../../addons/libSND/README.md), [voice controls](#mix-software-voices) | [Cues and stems](../../examples/dreamcast/sound/sound-project) |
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

## Construct an audio project

Use the [AICA constructor](../../utils/aica/aica.py) from the SDK root. Python 3 drives the existing ARM build, DSP encoders and native asset builders. Source the Dreamcast environment first. Give each invocation a new output directory with an existing parent. Keep `manifest.json` with the game build.

```sh
python3 utils/aica/aica.py firmware audio-core --modules
python3 utils/aica/aica.py firmware audio-score --modules banks music sequence
python3 utils/aica/aica.py firmware audio-full
python3 utils/aica/aica.py dsp utils/aica/example.json effects
gmake -C kernel AICA_FIRMWARE="$PWD/audio-score/stream.drv"
```

### Select the ARM services

The default SDK image contains every service. Omitting `--modules` builds that image. An empty list keeps raw voices, streaming support, synchronized start and stop, observation and completion. Add services in any order.

| Service | Requires | Adds |
| --- | --- | --- |
| `banks` | Core | Sample bank registration and layers |
| `music` | `banks` | Resident synthesizer, MIDI messages, channel mix and activity reports |
| `sequence` | `music` | Score resources and live sequence transport |
| `midi` | `music` | MIDI input, queued output and thru |

The constructor uses a fresh build directory, checks the linked optional services and feature mask, and runs the ARM instruction and layout checks. The output includes `prog.elf`, `prog.map` and `stream.drv`. A smaller program leaves the command, sample and service addresses unchanged. The manifest lists the base compiler options in `flags`. Objects in `size_objects` use `-Os` in place of `-O2`. Sequence objects keep `-O2`. The layout report describes a fixed RAM partition. It does not measure runtime stack depth or CPU load.

`AICA_FIRMWARE` selects the embedded ARM image when building the kernel. Use a checked output from the same SDK revision. Run `gmake -C kernel` without an override to restore the full image. Relink the game after each change. Inspect `snd_driver_get_status()` at startup. A prebuilt driver is supplied for environments without the ARM compiler.

Prepare delayed voices and submit their 64-bit mask to `snd_channels_start_sync`. Use `snd_channels_stop_sync` on a nonempty mask of exclusively owned raw channels. Firmware stages the selected keys and issues one global execute. An overlapping music claim rejects the entire group. Successful submission reports queue admission. Keep every sample pinned through release tails and any outstanding transfers.

### Send MIDI bytes

Build the `midi` service and check `SND_DRIVER_FEATURE_MIDI_OUTPUT`. On a directly controlled open port, call `aica_music_owner_set_input_mode(owner, port, generation, 1)` first. Reading output status also consumes input. A single firmware service handles both directions, up to 16 polls per pass. Incoming channel messages can play notes on the selected port.

Submit `aica_music_owner_command(owner, AICA_MUSIC_WIRE_OUTPUT, port, generation, args)`. For each operation wait for a successful receipt and consume it before the next command. The four words in `args` select the operation.

| Arguments | Effect |
| --- | --- |
| `{3, 0x90, 60, 96}` | Queue a note-on. Submit one to three raw bytes and zero unused words. |
| `{AICA_MIDI_STATUS, 0, 0, 0}` | Read the output counters without adding data. |
| `{AICA_MIDI_THRU, 1, 0, 0}` | Forward incoming bytes. Set the second word to zero to stop forwarding. |

The eight-byte queue accepts a whole request or reports busy. Drain before changing thru. Thru excludes explicit writes and can drop bytes on overflow. Check `receipt.midi` for `queued`, `written`, `dropped`, `overflows` and `thru`. Written bytes have reached the AICA FIFO. The receiving device provides no acknowledgment here. Disabling input discards pending software output. The physical MIDI path still needs console testing.

For a loopback check, connect MIDI OUT to MIDI IN on a dedicated MIDI interface with no other sender. Leave thru off to prevent feedback. Build `gmake -C examples/dreamcast/sound/music-live loopback` and run `midi-loopback.elf` after a fresh boot. It sends three pan changes on channel 16, reads back each value from the synthesizer and checks the FIFO counters. A disconnected input should never produce `MIDI LOOPBACK PASS`.

### Change one MIDI channel

Use the [music owner](../../utils/aica-music-client/music_live.h) with a published bank and an open port. Check for `SND_DRIVER_FEATURE_CHANNEL_MIX`. Ports are numbered 0–7 and channels 0–15. Keep the port generation returned by OPEN. The following call queues a pan change on channel 0 of a directly controlled port.

```c
uint32_t mix[4] = {0, AICA_MIX_PAN, 40, AICA_MIX_LIVE};
int rc = aica_music_owner_command(&music, AICA_MUSIC_WIRE_MIX,
                                  port, generation, mix);
```

For a port bound to a sequence, pass the same four arguments to `asql_owner_command(&sequences, ASQL_MIX, port, generation, mix)`. A direct write to that port returns a busy receipt. Serialize submissions. After a nonnegative return, poll the submitting owner, check the receipt result and consume it before sending another command. A successful mix receipt acknowledges a place in the 64-entry music queue. A busy result leaves that edit out of the queue.

`AICA_MIX_FUTURE` changes the starting mix of subsequent notes. Sounding voices keep their previous values across pitch bends and fades. `AICA_MIX_LIVE` also updates the selected field on sounding voices. A note started again after a pause uses the current starting mix.

| Field | Value | Effect |
| --- | --- | --- |
| `AICA_MIX_VOLUME` | 0–127 | Channel gain before expression. Opens at 100. |
| `AICA_MIX_PAN` | 0–127 | Offset from center 64, combined with tone and port pan. |
| `AICA_MIX_BUS` | 0–15 | DSP input. Use `AICA_MIX_INHERIT` to restore each tone's own bus. |
| `AICA_MIX_SEND` | 0–15 | Send level before port trim. `AICA_MIX_INHERIT` restores the tone level. |
| `AICA_MIX_PITCH_LFO`, `AICA_MIX_AMP_LFO` | 0–127 | Add up to seven steps to the tone's pitch or amplitude modulation depth, capped at seven. |

CC1, CC7 and CC10 remain live changes for pitch modulation, volume and pan. CC121 restores channel defaults on current and future notes while retaining bank and program. Port RESET clears port offsets and mute. It leaves the channel mix intact.

### Read channel activity and ARM load

Submit `AICA_MUSIC_WIRE_INSPECT` through the music owner with `{channel, 0, 0, 0}` and the open port generation. This read is allowed during sequence playback. On success, copy `music.client.receipt.snapshot` before the next request. It reports the applied starting mix, program, bank, expression, sustain, bend and logical voice count. `active_channels` is a mask for this port. `bound_ports` is the global sequence binding mask. Use `ASQL_QUERY` for the transport state and position.

* `queued` in the outer receipt is the current global music backlog. The snapshot records total admissions and peak occupancy. Mix events share the queue with notes. A read can overtake queued work.
* For a live edit on an otherwise quiet queue, wait for the expected mix, zero `queued` and zero `updates_pending`. Use a deadline and inspect channel status when the actual routing matters. A snapshot alone cannot establish physical playback or sample retirement.
* `work_ticks` covers the previous completed ARM service pass. `peak_ticks` is the largest sample. Both exclude the idle wait and DSP park. Clock synchronization restarts the current timing sample. Convert to nominal milliseconds with `ticks * 100.0 / 441.0`. These are elapsed AICA timer ticks, without a CPU utilization estimate. Peaks persist until driver initialization. `passes` wraps at 32 bits.

[Music live](../../examples/dreamcast/sound/music-live) checks the bus of a held note after both kinds of edit. [Sequence live](../../examples/dreamcast/sound/sequence-live) pans a playing chord and prints queue and timing measurements.

### Author a DSP program

The [example manifest](../../utils/aica/example.json) builds six presets. Set `HOST_CC` to a native compiler if `cc` is unavailable. Include `programs.h` in one translation unit or add individual `program-ID.dsp` images to a pack. Preset IDs range from 0 to 127.

| Effect | Parameters |
| --- | --- |
| `gain` | Routes of input address, unique return index and signed Q12 gain |
| `delay` | Input, return, ring selector, dry Q12 and up to four lines of delay samples, feedback Q12 and wet Q12 |
| `reverb` | Input and return for a four-comb wet signal |
| `modulation` | Input, modulating input and return |
| `stereo` | Four or eight pairs of mixer input and maximum gain. Generates paired returns and 128 equal-power pan positions per source |
| `program` | Up to 128 instruction objects with [native fields](../../utils/aica-dsp-tool/dsp_build.h), optional `q12` per step, ring selector and optional address words |

Mixer inputs use addresses 32 through 47. Signed Q12 spans −4096 through 4095. The ring selectors 0 through 3 reserve 16, 32, 64 or 128 KiB. For all effects except `stereo`, supply `returns` as triples of index, level 0–15 and pan 0–255. Omitted returns are silent. Route a voice to the corresponding mixer bus with a nonzero send. Reduce the direct level for a wet-only path.

```c
#include "programs.h"

int load_room(void) {
    return snd_dsp_program_load_preset(&aica_program_1, aica_mix_1, 1, 1, 100);
}
```

For preset 5, pass `aica_spatial_5` and the current DSP generation to `snd_dsp_set_spatial_positions`. A byte of `0xc0` enables a source at center, `0x80` moves it fully left and `0xff` fully right. Leave bit 7 clear to preserve the current position. The codec validates structure. Listen for clipping and verify instruction dependencies, delay initialization and stability on target. The manifest lists both the allocated ring size and `uses_ram`. The latter is true when instructions read or write sound RAM.

### Change an effect during music playback

Install delay, reverb and any other program with `uses_ram` set before claiming a resident voice pool. While that pool is claimed, the loader rejects replacement or removal of a program that accesses sound RAM. It also rejects an incoming program with such instructions. A logical music reset or quiesce retains the claim.

For a program that uses only DSP registers, first set all effect sends to zero through their respective owners. Observe the updated channel routing before changing the program. A live send returns `EBUSY`. Do not use raw channel commands to override a managed voice.

The SH-4 drains pending commands and asks the ARM to park between service passes. Acknowledgment freezes software updates, including sequence, MIDI, observation and timed-stop servicing. Hardware voices and the clock keep running. Service resumes after the change or a rejected attempt. Budget for input buffering and timing jitter during this interval. A pause timeout cancels the request before any program change. Drivers that advertise music without `SND_DRIVER_FEATURE_SERVICE_GATE` return `ENOTSUP`.

Call `snd_dsp_wait_resume(timeout_ms)` for a positive acknowledgment before depending on further service progress. If this wait times out, retry the wait. A successful program change remains committed. The acknowledgment covers the ARM service loop only. It cannot establish when the DSP or a voice last accessed memory.

Build the combined test with the supplied effect manifest and the full firmware.

```sh
gmake -C examples/dreamcast/sound/music-live dsp DSP_DIR="$PWD/effects"
```

Run `music-dsp.elf`. It checks a live note before and after changing the program, tests rejected sends and memory programs, then quiesces while retaining the bank and physical channels.

### Build and load a sound pack

Save a project like this beside the named files. Paths resolve relative to the manifest.

```json
{
  "assets": [
    {"id":1, "name":"PIANO", "type":"dls", "source":"piano.dls", "scores":["theme.mid"]},
    {"id":2, "name":"THEME", "type":"midi", "source":"theme.mid"},
    {"id":5, "name":"RACE", "type":"stems", "tracks":["bass.wav","lead.wav"]},
    {"id":9, "name":"ROOM", "type":"dsp", "source":"effects/program-1.dsp"}
  ]
}
```

```sh
python3 utils/aica/aica.py pack project.json soundtrack
python3 utils/aica/aica.py preview soundtrack/sounds.ksp 5 audition --frames 220500
gmake -C addons/libSND
gmake -C examples/dreamcast/sound/sound-project
```

Use increasing, nonzero 32-bit IDs and unique uppercase identifiers. A pack holds up to 1,024 assets. `cues.h` exports `SND_CUE_NAME`, `markers.h` exports MIDI marker lists and `manifest.json` maps each marker index to text and tick. The binary `sounds.ksp` has a 32-byte directory record per cue and 32-byte aligned payload offsets. Provide an aligned base when a downstream consumer needs aligned data.

* `midi` accepts format 0 or up to 128 tracks in format 1 or 2 at 1–9,600 ticks per quarter note. For synchronous tracks the converter merges channel messages, tempo changes, markers and cues by tick. Events at the same tick follow file order. Each track has its own running status and the song lasts through the latest end-of-track event. SMPTE divisions support 24, 25, 29.97 and 30 frames per second. A fixed clock ignores tempo changes in that mode. Format 2 produces one independent ASQ program per track. Start each with a fresh port state. Its marker lists use `snd_markers_p0_NAME`, `snd_markers_p1_NAME` and so on, with IDs indexing the manifest across all programs. F0 and F7 require `"export_sysex":true`. This records each tick, status and hexadecimal payload in the manifest only. ASQ does not transmit those bytes. Omit score-based patch trimming for such files because their instrument selection can depend on external state.
* `dls` accepts PCM8 or PCM16 regions with Level 1 region headers, a seven-bit bank, drums, key and velocity splits, tuning and one forward loop. The importer uses native level and envelope defaults in place of DLS attenuation and articulation. Interleaved stereo becomes two hard-panned ABK v2 layers and costs two voices per note. Mono-only imports use v1. Author additional layers and articulation in ABK when needed.
* `abk` and `asq` accept validated native banks and sequences. `wave` stores a WAV container and `data` stores opaque bytes. `dsp` carries a single program and mixer. Call `snd_pack_dsp` to decode and validate before installation.
* `capture` takes a raw signed mono PCM16 little-endian file with a required `rate` in Hz and stores it as a WAV cue. For [SIP](../../examples/dreamcast/maple/sip-buffered), save only the returned samples in signed 16-bit mode. Convert µ-law input separately.
* `stems` accepts 1–16 PCM16 WAVs with the same sample rate and channel count. Shorter tracks have zero-filled tails. Storage is 32 bytes plus frames × tracks × channels × 2 bytes. Budget refill time for every track even when muted.

Open `audition/preview.wav` to check a WAV cue or the unity-gain stereo sum of a stem set. The report gives the source length, rendered frames and clipped output samples. Preview defaults to 480,000 frames. It excludes cue mix settings, DSP and hardware playback.

The pack manifest estimates retail sound RAM. It reserves the first `0x30000` bytes, rounds whole ABK and ASQ uploads and expanded event storage to 32 bytes, and budgets the largest DSP ring twice at replacement, including alignment. The default report permits packs larger than RAM for selective loading. To enforce a limit, add `"budget":{"extra_bytes":131072,"limit_bytes":1900544}` at the top level. Include streams, cache and other simultaneous allocations in `extra_bytes`. Even a passing estimate cannot guarantee contiguous space, available slots or permission to switch a RAM-using DSP program during playback.

To trim a DLS bank, list 1–128 MIDI files in `scores`. Each score starts with bank and program zero on every channel. The converter follows bank select (CC32) and program changes, keeping the entire patch for each positive-velocity note-on. It preserves patch numbers and fails if a requested patch is absent. Set `"gm_drums":true` when the playback port treats channel 10 as percussion. The default is false.

Omit both fields to import the full bank, for example when gameplay selects patches independently of the score. Check `patches` and `payload_bytes` in the generated manifest to see which instruments were included and how much sample data they use.

Zero the [pack and asset handles](../../addons/include/dc/sound/pack.h). Mount an immutable image or service `snd_pack_begin` and `snd_pack_step` with a separate staging buffer. A step makes at most one bounded synchronous read. A failed reload leaves the previous image live. Retry a busy final step after releasing borrowers. Cancel only between steps. Keep each borrowed asset alive until every player, transfer and callback using it has retired. Release the borrow exactly once. Unmount before freeing the image.

For background staging, initialize `snd_loader_t *loader = NULL` and call `snd_loader_start` with the live pack, separate staging storage, reader, user data and a byte budget per read. Keep the old image mounted. `snd_loader_poll` returns 0 while pending and 1 after joining and publishing. On `EBUSY` with a live loader, release outstanding borrows and retry. To abandon the load, call `snd_loader_cancel` from the owner thread. It waits for an active read. Keep all inputs and buffers alive until the handle becomes null. Successful publication transfers the staging buffer into the live pack.

Use `snd_pack_get` for a specific ID. `snd_pack_select` chooses among cues matching type, `group` and `variation`. Supply a counter for round-robin variation or a game-generated random value. The caller applies the cue's `volume` and `pan`. Both default to full volume and center. All four metadata fields are bytes.

Include `$(KOS_BASE)/utils/aica/music.mk` after `Makefile.rules` and add `$(AICA_MUSIC_OBJS)` to the game link. Follow [sequence-live](../../examples/dreamcast/sound/sequence-live) for the experimental music owners. Feed the borrowed ABK pointer and byte count to `abk_bank_stage` and ASQ to `asq_owner_begin`. Retain their backing objects for the required lifetime. Quiescing the music owner preserves physical voice leases.

### Control playback and memory

* The [sound project example](../../examples/dreamcast/sound/sound-project) generates two tones, embeds a pack and mixes both tracks into one ordinary stereo stream. Use `snd_stems_mix` between render calls to set per-track fades in frames. Seek, pause and loop share one source position. The render marker counts buffered frames ahead of audible playback.
* Use [control points](../../addons/include/dc/sound/scene.h) with increasing keys. Evaluate elapsed milliseconds for a fade or engine speed for a continuous effect. Apply selected fields to a channel or stream. Stop servicing to cancel. For a smooth replacement, use the last submitted point as the first point of the new curve.
* Bind a voice table with `snd_group_bind` using channel numbers and the group, volume and pan of each selected cue. Start delayed raw voices together with `snd_group_start`. Call `snd_group_fade` with volume, signed pan bias and a Q16 pitch ratio up to 16×. Service at your desired control cadence until `snd_group_service` returns 1. A replacement fade starts at the current curve value. Mix updates are sequential. `snd_group_stop` uses one mask. Retain exclusive ownership across all these calls.
* Arm a sorted marker list with a port, session and START token. `snd_markers_poll` queries managed finite mono PCM16 twice, with the timeout applied per call. Serialize it with all commands. Feed a monotonic musical tick count directly to `snd_markers_update`. Rearm on seek or generation change. Dispatch from the owner thread. Compare `observed` with `position` to measure lateness and inspect `dropped` for overflow. This is polling with no interrupt timing guarantee.
* The [sound RAM cache](../../addons/include/dc/sound/cache.h) starts allocations pinned. Hold pins for every active user. Only unpinned, nonfixed entries participate in least-recently-used eviction. Free fixed entries explicitly. Release all cache entries before allocator shutdown. A failed allocation can still evict eligible entries.

### Mix software voices

Link `-lSND` after game objects and include [mixer.h](../../addons/include/dc/sound/mixer.h). Start with `snd_mixer_init`, a caller-owned array of 1–64 voices, an output rate, a nonzero session and an optional zeroed event queue. Use one thread for edits and rendering. Budget CPU for the active voices and any blocking reads.

1. Use `snd_mixer_cue` for a packed PCM WAV. Use `snd_mixer_play` for unsigned PCM8 or signed little-endian PCM16, mono or stereo. Supply resident bytes or a synchronous reader with a private cache per voice. `snd_slice_read` adapts a bounded file or archive range and completes short reads.
2. Keep the returned nonzero token. A full mixer can replace the oldest voice at the lowest eligible priority. Check `snd_mixer_status` before relying on a previous token. A voice releases its cue when it ends, fails, stops or is replaced.
3. Choose a half-open source frame range with `snd_mixer_loop` or pass two zeroes to disable looping. `snd_mixer_set` and `snd_mixer_group` ramp rate, gain, balance and send over output frames. Use `snd_engine_eval` for a parameter curve with semitone and cent shifts. Set `logarithmic` before a gain edit for approximately 6 dB per 32 volume steps.
4. Call `snd_mixer_render` from a refill thread with distinct interleaved stereo PCM16 buffers for the main mix and optional effects send. Pitch uses nearest-neighbor sampling. Mixes saturate independently. Route the send explicitly. Check `errors` for failed readers. Markers count rendered frames and can precede audible playback.
5. Retire the output stream and its callbacks before freeing their storage. Call `snd_mixer_stop_all` to drop remaining source borrows. Direct AICA voices still require sample pins through release and final hardware use.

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
