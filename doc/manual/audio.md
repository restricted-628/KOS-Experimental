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

Up to 16 stream handles share the available PCM channels and sound RAM. For example, 16 stereo handles with 8 KiB per channel use 32 channels and 256 KiB of sound RAM. The handle limit is independent of the CPU time available for each refill. The [status example](../../examples/dreamcast/sound/stream-status) exercises this configuration at 8 kHz, checks exhaustion and releases the handles before starting a larger stream.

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

`aica.py pack` runs the SDK directory and DSP readers on the finished file
before publishing the project. Set `HOST_CC` to the native C compiler.
For this immutable image choose `snd_pack_mount_project`, `snd_pack_begin_project`
or `snd_loader_start_project`. On SH-4, the pack retains this choice through
publication. Directory scanning and DSP instruction validation during unpacking
are then optional diagnostics. Hardware installation still checks the actual
program and work area. Keep ordinary mount, begin and loader calls for external
images. Rebuild consumers of `snd_pack_t` and `snd_pack_load_t` together.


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

Every ARM source build runs the layout check before embedding new firmware. It requires Python 3. The prebuilt fallback needs no ARM tools. The constructor uses a fresh build directory, checks the linked optional services and feature mask, and runs the ARM instruction and layout checks. The output includes `prog.elf`, `prog.map`, `stream.drv`, `profile.h` and `manifest.json`. A smaller program leaves the command, sample and service addresses unchanged. The manifest lists the base compiler options in `flags`. Objects in `size_objects` use `-Os` in place of `-O2`. Sequence objects keep `-O2`. Both profiles use `-fno-peephole2` to avoid ARM zero tests that give incorrect results in Flycast 2.7. The layout report describes a fixed RAM partition. It does not measure runtime stack depth or CPU load.

`AICA_FIRMWARE` selects the embedded ARM image when building the kernel. Use a checked output from the same SDK revision. Run `gmake -C kernel` without an override to restore the full image. Relink the game after each change. Inspect `snd_driver_get_status()` at startup. A prebuilt driver is supplied for environments without the ARM compiler.

Prepare delayed voices and submit their 64-bit mask to `snd_channels_start_sync`. Use `snd_channels_stop_sync` on a nonempty mask of exclusively owned raw channels. Firmware stages the selected keys and issues one global execute. An overlapping music claim rejects the entire group. Successful submission reports queue admission. Keep every sample pinned through release tails and any outstanding transfers.

Check the local bundle with `python3 utils/aica/aica.py verify audio-full`. Add `--rebuild` to rerun layout checks with the configured toolchain and compare image bytes by SHA-256, service mask and memory budgets. A bundle check detects mismatched artifacts. It cannot authenticate the source of a manifest. Rebuild older bundles to produce the new hashes.

Include the generated `profile.h` in a game that needs a specific service set. After `snd_init`, call `snd_driver_get_status(&status, 1000)` from a thread. On success, `aica_profile_missing(&status)` returns the required bits absent from the running firmware. A zero result establishes feature coverage only. Check the command rejection, malformed packet and dropped response counters when diagnosing a stalled client.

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

### Schedule exported MIDI data

Opt in with `"export_sysex":true` on a MIDI asset. The constructor emits an audit trail in the manifest and timed blocks in `midi.h`. An F0 event includes the initial wire byte. An F7 continuation or escape contributes only its payload. Inspect raw messages before using them with an external device.

Use `music.mk`, link `-lSND`, and include `aica_transport.h` and the generated `midi.h`. On a separate direct music port with input mode enabled and thru disabled, arm `snd_midi_cursor_t` with `snd_midi_arm`, the generated `snd_midi_NAME` array and count, and the current session, port and generation. Format 2 uses `snd_midi_p0_NAME`, `snd_midi_p1_NAME` and so on. An empty list emits no symbol.

Initialize a persistent `uint32_t cookie = 0`. Call `aica_midi_step(&owner, &cursor, tick, &cookie)` with monotonic score ticks. Return 0 means service again, 1 means all bytes entered the queue and a negative return means inspect the owner. A busy queue leaves the same bytes pending. On timeout preserve cursor, owner and cookie. Retry only the exact pending owner command. Do not interleave another producer, rewind the cursor or disable input until pending commands and output have drained. The resident synthesizer does not interpret vendor SysEx.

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
| `AICA_MIX_GROUP_GAIN` | 0–255 | Live only. Multiplies channel output after expression. Opens at unity (255). |

Group gain requires `SND_DRIVER_FEATURE_GROUP_GAIN`. It operates independently of the six note fields in the inspection snapshot. An older driver returns `ENOTSUP` through the owner before submission.

CC1, CC7 and CC10 remain live changes for pitch modulation, volume and pan. CC121 resets modulation, expression, sustain, pitch bend and RPN selection. It preserves volume, pan, routing, group gain, amplitude modulation, bend range, bank and program. Sounding notes retain their individual routing even when future notes use a different mix. Port RESET clears port offsets and mute. It leaves the channel mix intact.

### Read channel activity and ARM load

Submit `AICA_MUSIC_WIRE_INSPECT` through the music owner with `{channel, 0, 0, 0}` and the open port generation. This read is allowed during sequence playback. On success, copy `music.client.receipt.snapshot` before the next request. It reports the applied starting mix, program, bank, expression, sustain, bend and logical voice count. `active_channels` is a mask for this port. `bound_ports` is the global sequence binding mask. Use `ASQL_QUERY` for the transport state and position.

* `queued` in the outer receipt is the current global music backlog. The snapshot records total admissions and peak occupancy. Mix events share the queue with notes. A read can overtake queued work.
* For a live edit on an otherwise quiet queue, wait for the expected mix, zero `queued` and zero `updates_pending`. Use a deadline and inspect channel status when the actual routing matters. A snapshot alone cannot establish physical playback or sample retirement.
* `work_ticks` covers the previous completed ARM service pass. `peak_ticks` is the largest sample. Both exclude the idle wait and DSP park. Clock synchronization restarts the current timing sample. Convert to nominal milliseconds with `ticks * 100.0 / 441.0`. These are elapsed AICA timer ticks, without a CPU utilization estimate. Peaks persist until driver initialization. `passes` wraps at 32 bits.

[Music live](../../examples/dreamcast/sound/music-live) checks the bus of a held note after both kinds of edit. [Sequence live](../../examples/dreamcast/sound/sequence-live) pans a playing chord and prints queue and timing measurements.

### Author a DSP program

The [example manifest](../../utils/aica/example.json) builds eight presets. Set `HOST_CC` to a native compiler if `cc` is unavailable. Include `programs.h` in one translation unit or add individual `program-ID.dsp` images to a pack. Preset IDs range from 0 to 127.

| Effect | Parameters |
| --- | --- |
| `gain` | Routes of input address, unique return index and signed Q12 gain |
| `delay` | Input, return, ring selector, dry Q12 and up to four lines of delay samples, feedback Q12 and wet Q12 |
| `reverb` | Input and return for a four-comb wet signal |
| `modulation` | Input, modulating input and return |
| `stereo` | Four or eight pairs of mixer input and maximum gain. Generates paired returns and 128 equal-power pan positions per source |
| `spatial` | Four or eight pairs of mixer input and gain (0–4095), optional `speakers` boolean, default true |
| `program` | Up to 128 instruction objects with [native fields](../../utils/aica-dsp-tool/dsp_build.h), optional `q12` per step, ring selector and optional address words |

Mixer inputs use addresses 32 through 47. Signed Q12 spans −4096 through 4095. The ring selectors 0 through 3 reserve 16, 32, 64 or 128 KiB. For all effects except `stereo` and `spatial`, supply `returns` as triples of index, level 0–15 and pan 0–255. Omitted returns are silent. Route a voice to the corresponding mixer bus with a nonzero send. Reduce the direct level for a wet-only path.

```c
#include "programs.h"

int load_room(void) {
    return snd_dsp_program_load_preset(&aica_program_1, aica_mix_1, 1, 1, 100);
}
```

For preset 5, pass `aica_spatial_5` and the current DSP generation to `snd_dsp_set_spatial_positions`. A byte of `0xc0` enables a source at center, `0x80` moves it fully left and `0xff` fully right. Leave bit 7 clear to preserve the current position. The codec validates structure. Listen for clipping and verify instruction dependencies, delay initialization and stability on target. The manifest lists both the allocated ring size and `uses_ram`. The latter is true when instructions read or write sound RAM.

#### Move a source between two speakers or headphones

Use `spatial` for a moving mono send. Each source has a pair of hard-panned returns. The DSP changes the level, arrival time and high-frequency content at the far ear. It crossfades between delays of 0, 10 and 20 samples at 44.1 kHz and blends each tap with the next sample to soften the far side. Speaker mode adds an inverted copy after 10 samples to reduce leakage from the nearer speaker. The result depends on speaker placement and listener position. Set `"speakers": false` for headphones. Both modes support four or eight independent inputs.

Preset 6 uses four speaker sources. Load it before claiming the resident music pool. Wait for resume, then route a mono channel to effect channel 0 (input 32) with `effect_send = 15` and `direct_level = 0`. Start at a low volume. A direct copy masks the spatial cues. Preset 7 demonstrates eight headphone sources.

```c
#include "programs.h"

int load_spatial(snd_dsp_status_t *state) {
    if(snd_dsp_program_load_preset(&aica_program_6, aica_mix_6, 6, 6, 100) < 0 ||
       snd_dsp_wait_resume(100) < 0)
        return -1;
    return snd_dsp_get_status(state);
}

int move_first(const snd_dsp_status_t *state, uint8_t position) {
    uint8_t positions[4] = {0x80 | (position & 127), 0, 0, 0};
    return snd_dsp_set_spatial_positions(state->generation, aica_spatial_6,
                                         positions, 4, 100);
}
```

Move through 0 (left), 64 (center) and 127 (right) in small increments. Update only changed sources. Abrupt coefficient changes can click. The DSP starts centered, including in a static host audition. For distance and rear cues, use the position returned by `snd_spatial_project` and apply the projected volume and cutoff to the voice separately.

The program owns a 16 KiB ring and uses 12 coefficients per source. Each distinct gain needs a 3 KiB position table in the generated header. Keep that header with the matching DSP image when using a pack. Silence sends and observe the channel snapshots before replacing or clearing the program. Follow the [DSP loader requirements](../../kernel/arch/dreamcast/include/dc/sound/dsp.h) for resident music and work memory.

### Audition DSP returns on the host

Pass a compiled preset and a 44,100 Hz mono or stereo PCM16 recording to the host monitor. For example, a one-second tail preserves echoes after the input ends.

```sh
python3 utils/aica/aica.py audition effects/program-2.dsp impulse.wav monitor --tail 44100
```

Listen to `monitor/preview.wav` and check the clipped-sample count in the manifest. `--left` and `--right` select distinct DSP inputs 32–49 and default to 32 and 33. Mono drives the first input only. The monitor decodes the actual DSPP image and renders the selected arithmetic, delay, modulation and gain instructions used by the constructors. It uses linear stereo return levels, starts with cleared history and rejects instructions outside the model. Check physical mixer levels, DSP scheduling and sound quality on the console.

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

Use increasing, nonzero 32-bit IDs and unique uppercase identifiers. A pack holds up to 1,024 assets. `cues.h` exports `SND_CUE_NAME`, `markers.h` exports PCM and MIDI marker lists. `manifest.json` maps each marker ID to its text and position. The binary `sounds.ksp` has a 32-byte directory record per cue and 32-byte aligned payload offsets. Provide an aligned base when a downstream consumer needs aligned data.

* `midi` accepts format 0 or up to 128 tracks in format 1 or 2 at 1–9,600 ticks per quarter note. For synchronous tracks the converter merges channel messages, tempo changes, markers and cues by tick. Events at the same tick follow file order. Each track has its own running status and the song lasts through the latest end-of-track event. SMPTE divisions support 24, 25, 29.97 and 30 frames per second. A fixed clock ignores tempo changes in that mode. Format 2 produces one independent ASQ program per track. Start each with a fresh port state. Its marker lists use `snd_markers_p0_NAME`, `snd_markers_p1_NAME` and so on, with IDs indexing the manifest across all programs. F0 and F7 require `"export_sysex":true`. This exports timed blocks for [separate MIDI output](#schedule-exported-midi-data). ASQ itself does not transmit them. Omit score-based patch trimming for such files because their instrument selection can depend on external state.
* `dls` accepts PCM8 or PCM16 regions with Level 1 region headers, a seven-bit bank, drums, key and velocity splits, tuning and one forward loop. The importer maps sample gain, constant Level 1 pitch, gain, mono pan and EG1 attack, decay, sustain and release to ABK controls. A region articulation list replaces the instrument defaults. Check `unmapped_region_connections`, `clamped_boost_regions` and `ignored_stereo_pan_regions` in the manifest. Envelope rates are approximate at reference pitch. Actual times vary with key scaling and playback frequency. Additional connections are counted for each affected region and preserved for software evaluation. Interleaved stereo becomes two hard-panned ABK v2 layers and costs two voices per note. Mono-only imports use v1. Author additional layers and articulation in ABK when needed.
* `abk` and `asq` accept validated native banks and sequences. `wave` stores a WAV container and `data` stores opaque bytes. `dsp` carries a single program and mixer. Call `snd_pack_dsp` to decode it before installation.
* `capture` stores raw mono samples as a WAV cue. Set `rate` in Hz and choose `"encoding":"pcm16le"` (default) or `"encoding":"ulaw"`. For [SIP](../../examples/dreamcast/maple/sip-buffered), save only the samples returned by the reader. Use `wave` for a finished WAV.
* `stems` accepts 1–16 PCM16 WAVs with the same sample rate and channel count. Shorter tracks have zero-filled tails. Storage is 32 bytes plus frames × tracks × channels × 2 bytes. Budget refill time for every track even when muted.

Open `audition/preview.wav` to check a WAV cue or the unity-gain stereo sum of a stem set. The report gives the source length, rendered frames and clipped output samples. Preview defaults to 480,000 frames. It excludes cue mix settings, DSP and hardware playback.

The pack manifest estimates retail sound RAM. It reserves the first `0x30000` bytes, rounds whole ABK and ASQ uploads and expanded event storage to 32 bytes, and budgets the largest DSP ring twice at replacement, including alignment. The default report permits packs larger than RAM for selective loading. To enforce a limit, add `"budget":{"extra_bytes":131072,"limit_bytes":1900544}` at the top level. Include streams, cache and other simultaneous allocations in `extra_bytes`. Even a passing estimate cannot guarantee contiguous space, available slots or permission to switch a RAM-using DSP program during playback.

To trim a DLS bank, list 1–128 MIDI files in `scores`. Each score starts with bank and program zero on every channel. The converter follows bank select (CC32) and program changes, keeping the entire patch for each positive-velocity note-on. It preserves patch numbers and fails if a requested patch is absent. Set `"gm_drums":true` when the playback port treats channel 10 as percussion. The default is false.

Omit both fields to import the full bank, for example when gameplay selects patches independently of the score. Check `patches` and `payload_bytes` in the generated manifest to see which instruments were included and how much sample data they use.

Zero the [pack and asset handles](../../addons/include/dc/sound/pack.h). Mount an immutable image or service `snd_pack_begin` and `snd_pack_step` with a separate staging buffer. A step makes at most one bounded synchronous read. A failed reload leaves the previous image live. Retry a busy final step after releasing borrowers. Cancel only between steps. Keep each borrowed asset alive until every player, transfer and callback using it has retired. Release the borrow exactly once. Unmount before freeing the image.

For background staging, initialize `snd_loader_t *loader = NULL` and call `snd_loader_start` with the live pack, separate staging storage, reader, user data and a byte budget per read. Keep the old image mounted. `snd_loader_poll` returns 0 while pending and 1 after joining and publishing. On `EBUSY` with a live loader, release outstanding borrows and retry. To abandon the load, call `snd_loader_cancel` from the owner thread. It waits for an active read. Keep all inputs and buffers alive until the handle becomes null. Successful publication transfers the staging buffer into the live pack.

Use `snd_pack_get` for a specific ID. `snd_pack_select` chooses among cues matching type, `group` and `variation`. Supply a counter for round-robin variation or a game-generated random value. The caller applies the cue's `volume` and `pan`. Both default to full volume and center. All four metadata fields are bytes.

Use `snd_pack_get_set` to acquire related assets together. Put the bank, sequence and DSP IDs and their expected types in a request array. Supply the same number of zeroed `snd_asset_t` slots. If any lookup or type check fails, the function returns all loans acquired during that call. This step only borrows the source bytes. Stage each resource with its normal owner and call `snd_pack_release_set` after every owner has finished using the bytes.

Include `$(KOS_BASE)/utils/aica/music.mk` after `Makefile.rules` and add `$(AICA_MUSIC_OBJS)` to the game link. Follow [sequence-live](../../examples/dreamcast/sound/sequence-live) for the experimental music owners. Feed the borrowed ABK pointer and byte count to `abk_bank_stage` and ASQ to `asq_owner_begin`. Retain their backing objects for the required lifetime. Quiescing the music owner preserves physical voice leases.

### Evaluate instrument modulation

For a bank with additional routes, include `modulation.h`. Pass the generated `snd_routes_NAME` array, count, bank/program/drum and note identity to `snd_modulation_eval`. The reader supplies each current source after its specified transform in signed Q15. Use 32768 for unity and provide control values separately. Reject sources or transforms your player does not implement. The output is the signed Q16 sum for the requested destination. For pitch, divide by 65536 to get cents. Apply it to the original voice setting at control rate. The ARM bank does not evaluate these routes automatically.

### Read or build a multi-unit map

```sh
python3 utils/aica/aica.py mlt-unpack game.mlt extracted
python3 utils/aica/aica.py mlt-pack extracted/map.json rebuilt
```

The first command writes the directory and each embedded bank. The second writes `rebuilt/banks.mlt`. A bank has a four-character type, number, original sound RAM address and reserved size. Leave out `source` for a reservation. Embedded payloads must start with their type, fit the reservation and occupy a multiple of 32 bytes. The supported subset covers versions 2 and 257, consecutive embedded payloads and disjoint 32-byte-aligned reservations within 2 MiB.

On the console, borrow a `data` asset, call `snd_multiunit_open`, then inspect entries with `snd_multiunit_bank`. Keep the original immutable image and loan live. The returned bytes are opaque. Original sound RAM addresses can overlap KOS firmware. Never DMA directly to those addresses. Playing an original bank still requires an appropriate decoder or conversion to native assets.

### Control playback and memory

* The [sound project example](../../examples/dreamcast/sound/sound-project) generates two tones, embeds a pack and mixes both tracks into one ordinary stereo stream. Use `snd_stems_mix` between render calls to set per-track fades in frames. Seek, pause and loop share one source position. The render marker counts buffered frames ahead of audible playback.
* Use [control points](../../addons/include/dc/sound/scene.h) with increasing keys. Evaluate elapsed milliseconds for a fade or engine speed for a continuous effect. Apply selected fields to a channel or stream. Stop servicing to cancel. For a smooth replacement, use the last submitted point as the first point of the new curve.
* Bind a voice table with `snd_group_bind` using channel numbers and the group, volume and pan of each selected cue. Start delayed raw voices together with `snd_group_start`. Call `snd_group_fade` with volume, signed pan bias and a Q16 pitch ratio up to 16×. Service at your desired control cadence until `snd_group_service` returns 1. A replacement fade starts at the current curve value. Mix updates are sequential. `snd_group_stop` uses one mask. Retain exclusive ownership across all these calls.
* Arm a sorted marker list with a port, session and START token. `snd_markers_poll` queries managed finite mono PCM16 twice, with the timeout applied per call. Serialize it with all commands. Feed a monotonic musical tick count directly to `snd_markers_update`. Rearm on seek or generation change. Dispatch from the owner thread. Compare `observed` with `position` to measure lateness and inspect `dropped` for overflow. This is polling with no interrupt timing guarantee.
* The [sound RAM cache](../../addons/include/dc/sound/cache.h) starts allocations pinned. Hold pins for every active user. Only unpinned, nonfixed entries participate in least-recently-used eviction. Free fixed entries explicitly. Release all cache entries before allocator shutdown. A failed allocation can still evict eligible entries.

### Drive layered effects and music together

The [sound project](../../examples/dreamcast/sound/sound-project) plays two looping voices at different pitches under five moving one-shots. It mixes them with two music stems and records the start of the resulting stream. Rebuild libSND and applications that allocate `snd_mix_voice_t` together.

1. Initialize an exclusive mixer. Open a zeroed `snd_bus_t` with that mixer and optional stems at the same sample rate. Use `snd_bus_mix` for master gain and balance without editing individual voices. A paused bus emits silence and freezes its fade and source clocks. On a short music read, the mixer advances only through the returned frames to keep effects synchronized. Use one bus per independently controlled group.
2. Give `snd_engine_start` a zeroed engine and up to 16 WAV layers. Each layer borrows a sorted control table and applies its own tuning and routing offsets. Keep the layer array and tables alive until stop. Set `direct` to 15 for full dry output, `send` to zero for no effects and `cutoff` to 8191 to bypass the software low-pass. At lower values the filter moves a fraction `(cutoff + 1) / 8192` toward the input each frame.
3. Call `snd_engine_update` with the new RPM and ramp length in output frames. If a layer was stolen, the call returns `ESTALE` before changing the remaining voices. Call `snd_engine_stop` to detach the survivors. A fade retains their pack loans until rendering finishes. Choose a fresh mixer session ID on restart.
4. For a moving mono cue, call `snd_spatial_project` with a fresh source point, clockwise degrees from forward, distance and audible range. Apply the output with `snd_mixer_control`. The return value also selects a row for a centered spatial DSP module. The stereo projection folds rear angles toward center and lowers the cutoff behind the listener.
5. Fill the stream with `snd_bus_render`. Use a separate send buffer if needed. Music completion leaves effects running. A music read error can return a short prefix. Advance only by that many frames. Retire the output stream before discarding callback storage. Stop the engine and bus, then release the music source.

### Coordinate music, streams and effects

Use `aica_transport.h` through `music.mk` with `-lSND`. Supply an ordered `aica_target_t` array. Each target names a software bus, an exclusive application-polled stream plus its original configuration and timeout, or a bound sequence owner, port, generation and MIDI channel. A volume command sets the bus master immediately at its target balance, scales both original stream channel levels, and sets the selected MIDI channel’s group gain. Song CC7 changes still scale within that gain. Pause and resume act on the entire sequence or bus. A stream target rejects pause and resume before any command is sent.

Zero an `aica_group_command_t`, submit with `aica_group_begin`, then call `aica_group_step` from the serialized owner. Wait for 1 before replacing the command. Zero means another step is required. On failure, `completed` counts the applied prefix. Resolve any pending receipt first. `aica_group_discard` drops only the unsubmitted suffix. Keep member objects live throughout. Never infer physical retirement from a logical stop.

### Record a WAV

Use [record.h](../../addons/include/dc/sound/record.h) from a single owner thread. Zero the recorder or call `snd_recorder_init` before first use. Finish or abort an active recorder before reopening it. Allocate 44 header bytes plus two bytes per sample per channel. At 11,025 Hz, five seconds of mono PCM16 occupy 110,294 bytes.

```c
static uint8_t wav[44 + 11025 * 5 * 2];
static snd_recorder_t rec;

int capture_begin(void) {
    return snd_recorder_memory(&rec, 11025, 1, wav, sizeof(wav));
}
```

For each positive `sip_stream_read` count, submit exactly those samples with `snd_recorder_pcm` or `snd_recorder_ulaw` according to the microphone format. Stereo mixer input uses interleaved pairs and counts frames. Advance by the number of frames accepted. Keep any unaccepted input for the next call. Pause with `snd_recorder_pause` and continue servicing the microphone independently to avoid overruns.

Use `snd_recorder_file` with a freshly truncated seekable binary stream, or `snd_recorder_open` with an absolute-offset writer. Keep blocking file operations outside the refill callback. On `EAGAIN`, retry after the writer has space. On `ENOSPC` at the configured capacity, finish the complete frames. Retry `snd_recorder_finish` until it succeeds or explicitly abort the recording. Only after success is the WAV header final. Keep the first `44 + rec.frames * rec.channels * 2` bytes and close any caller-owned file. Stopping the recorder does not stop the microphone.

### Match isolated voice commands

Build [voice-commands](../../examples/dreamcast/sound/voice-commands) with `gmake -C examples/dreamcast/sound/voice-commands`. Follow the serial prompts to teach two words and repeat either one. With no microphone it runs a generated-tone codec and template check. The example uses `snd_ulaw_encode` and `snd_ulaw_decode` to round-trip the capture before analysis.

Call `snd_speech_analyze` on one mono take per command, then use `snd_speech_match` on a separate take at the same rate. The dictionary selects the active vocabulary. Additional recordings may share an ID. The matcher trims quiet windows and aligns short signal patterns over time. Calibrate the amplitude gate and rejection cost with independent recordings, including unrelated speech and background noise. A tie between different commands or a cost beyond the threshold returns zero. This facility has no continuous dictation or built-in language model.

### Place cues in a recording or score

Add `markers` to a `wave`, `capture` or `midi` asset. These examples use zero-based source positions.

```json
[
  {"id":1, "name":"HIT", "type":"wave", "source":"hit.wav",
   "markers":[{"frame":0,"text":"start"},{"frame":3307,"text":"midpoint"}]},
  {"id":2, "name":"SONG", "type":"midi", "source":"theme.mid",
   "markers":[{"offset":22,"text":"first event"}]}
]
```

For PCM, one frame contains a sample for each channel. The builder sorts by frame and retains declaration order for ties. Each ID in `markers.h` indexes that asset’s `markers` array in `manifest.json`, which retains the text. Include `markers.h` and pass the generated list after starting a cue.

```c
uint32_t key = snd_mixer_cue(&mixer, &pack, SND_CUE_HIT, 1);
if(key && snd_mixer_markers(&mixer, key, snd_markers_HIT,
                            sizeof(snd_markers_HIT) / sizeof(snd_markers_HIT[0])))
    snd_mixer_stop(&mixer, key, 0);
```

Keep the list immutable until replacement or voice retirement. Use `snd_mixer_markers(&mixer, key, NULL, 0)` to disarm. A new list replaces the single marker from `snd_mixer_marker` and vice versa. The [sound project](../../examples/dreamcast/sound/sound-project) checks both positions on five successive cues. Rebuild code that allocates `snd_mix_voice_t` arrays with the updated header and libSND.

Use `snd_event_take` or `snd_events_dispatch` on the serialized owner thread. For multiple listeners, `snd_events_route` dispatches by source, session and generation, counts unmatched events and defers events posted by handlers to the next call. Check `source`, `session` and `generation` against the packed cue ID, mixer session and voice token. A raw clip has source zero. Queue entries contain copied values and can outlive a stolen voice. `position` counts output frames from mixer initialization. High pitch can cross several cues in one output frame. Slow playback reports a repeated frame once. Loop crossings report the markers again. Check `dropped` if the 32-entry queue fills.

For MIDI, `offset` is the byte index in the original file at the first byte of an event's delta time. The first event after a standard header and one track header starts at 22. The builder rejects duplicate offsets and offsets inside events. It maps each cue to the tick after applying that delta, preserves embedded markers and leaves the ASQ playback bytes unchanged. A list can contain up to 4,096 entries including embedded markers.

Arm `snd_markers_SONG` with `snd_markers_arm` for each playback generation. For format 2, choose the list for the current program. On a successful `ASQL_QUERY` for that playback, feed `((uint64_t)receipt.ticks[1] << 32) | receipt.ticks[0]` to `snd_markers_update`. Rearm on a new program or restart. The event records both the requested and observed tick. These notifications follow the renderer or the polled score clock and can differ from audible playback time.

### Mix software voices

Link `-lSND` after game objects and include [mixer.h](../../addons/include/dc/sound/mixer.h). Start with `snd_mixer_init`, a caller-owned array of 1–64 voices, an output rate, a nonzero session and an optional zeroed event queue. Use one thread for edits and rendering. Budget CPU for the active voices and any blocking reads.

1. Use `snd_mixer_cue` for a packed PCM WAV. Use `snd_mixer_play` for unsigned PCM8 or signed little-endian PCM16, mono or stereo. Supply resident bytes or a synchronous reader with a private cache per voice. `snd_slice_read` adapts a bounded file or archive range and completes short reads.
2. Keep the returned nonzero token. A full mixer can replace the oldest voice at the lowest eligible priority. Check `snd_mixer_status` before relying on a previous token. A voice releases its cue when it ends, fails, stops or is replaced.
3. Choose a half-open source frame range with `snd_mixer_loop` or pass two zeroes to disable looping. `snd_mixer_set` and `snd_mixer_group` ramp rate, gain, balance and send over output frames. Use `snd_engine_eval` for a parameter curve with semitone and cent shifts. Set `logarithmic` before a gain edit for approximately 6 dB per 32 volume steps.
4. Call `snd_mixer_render` from a refill thread with distinct interleaved stereo PCM16 buffers for the main mix and optional effects send. At fractional positions the mixer interpolates between adjacent frames. It wraps to the loop start or holds the last frame of a one-shot clip. A reader may need to refill the cache for the second frame. Mixes saturate independently. Route the send explicitly. Check `errors` for failed readers. Markers count rendered frames and can precede audible playback.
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
