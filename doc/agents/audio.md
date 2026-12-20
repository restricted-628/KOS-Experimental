# AICA, SPU transfers, DSP and audio streams

Task guide for KOS Experimental. Read root `AGENTS.md` first; this is a
routing aid, not permission for broad changes. Owning lane: **AICA audio**.

## Scope and entry points

ARM command firmware, SH-4 transport, sound RAM, playback/DSP, PCM streams and bounded ADX support.

- `kernel/arch/dreamcast/sound`
- `addons/libSND` and `addons/include/dc/sound` — SH-4 voices, buses, engine layers, recording, packs, scene controls, cache, markers and stems. The kernel retains hardware and transfer ownership.
- `utils/aica` — firmware profiles and verification, DSP construction and audition, music clients and group transport, multi-unit maps and sound packs. See [audio projects](../manual/audio.md#construct-an-audio-project) and `tests/sound-project-test`.
- `snd_gdstream.c` and `dc/sound/gdstream.h` — direct READ2 playback, coordinated with [G1](disc-g1.md). Exercise `make playback` in `examples/dreamcast/cdrom/direct-aica`.
- `kernel/arch/dreamcast/hardware/spu.c`
- `kernel/arch/dreamcast/hardware/spu_request.c`
- `kernel/arch/dreamcast/include/dc/sound`
- `kernel/arch/dreamcast/include/dc/spu.h`
- `kernel/arch/dreamcast/sound/arm` — firmware source, startup and image build
- `environ_dreamcast.sh` — ARM compiler/assembler settings (integration co-review)
- `utils/kos-chain/Makefile.aica.cfg` — AICA toolchain configuration (integration co-review)
- `arm/aica_music.c` and `arm/aica_music_wire.c` — ordered mix events and activity snapshots. Bound writes use `ASQL_MIX` through the sequence owner. Check future and live routing with `music-live` and `sequence-live`.
- `utils/aica-music-client` — explicit private live owner/client; retained physical
  pool and bank ownership, no automatic reset/shutdown or natural completion.
- `utils/aica-sequence-tool/native` — private catalog, publication protocol and
  upload owner; `make catalog-test catalog-sanitize wire-test wire-sanitize
  client-test client-sanitize owner-test owner-sanitize`. Mocked transfer results
  establish host ownership behavior, not device execution or sample retirement.
- The same native directory provides `live-test live-sanitize live-owner-test
  live-owner-sanitize` for sequence control, clock, binding and host transport.
- `utils/aica-bank-tool` — private original bank authoring; `native/` contains
  byte-safe validation/planning and a caller-owned unpublished PCM uploader.
  This is not an installed bank API or ARM bank playback implementation.
- `utils/aica-sequence-tool` — original ASQ authoring and native admission;
  `native/catalog.h` owns caller-backed sequence resources through validation,
  play, pause and chaining. CPU data leases do not retire physical voices.

Relevant existing documentation (dated claims must be rechecked):

- `doc/history/audio-capability-audit.md`
- `doc/history/sound-output-audit.md`
- `doc/manual/audio.md`
- `doc/history/sound-input-audit.md`

## Preserve these boundaries

- Track ARM firmware, SH-4 host transport and AICA DSP programs separately;
  their instruction sets, toolchains and validation are not interchangeable.
  Current firmware build flags select arm7di; verify actual compiler/ABI/output
  before changing flags. Do not inherit SH-4 SH4ZAM or language settings blindly.
- Keep host transport, firmware and bank formats versioned. Publish the native interface and keep research material private.
- Follow firmware source through ELF, stream.drv, generated embedding and the
  actual host load. Check the prebuilt fallback separately for protocol drift;
  a successful SH-4 build does not prove the ARM source was rebuilt.
- Keep command/firmware capability negotiation and SH-4/ARM layouts synchronized; rebuilding host code alone does not update embedded firmware.
- Separate channel/RAM/transfer ownership, command acceptance and actual playback progress. Trace stream ring geometry, callbacks, underrun and teardown.
- The optional sound poller may block; do not silently move it onto a shared fiber carrier or add mandatory background cost.
- Stereo SQ mapping, sample order and tails need their own checks. Codec profile bounds do not imply general format compatibility.

## Coordinate before changing

- IRQ/G2 and cache/SQ
- Maple SIP capture
- Services for optional polling
- Storage for compressed input
- Integration for ARM toolchain/build changes; kernel retains shared G2/IRQ/cache
  mechanisms and global shutdown ordering. Audio owns its producer/drain contract.

## Validation entry points

Host test directories with inspected Makefile targets:

- `tests/aica-firmware-check` — required integration validation for ARM firmware
  changes: `make -C kernel/arch/dreamcast/sound/arm check-layout`. Explicit Python 3
  static image/stack/helper/state check; ordinary builds do not run it automatically.

- `tests/aica-command-test` — candidate `make -C tests/aica-command-test test` in an assigned checkout.
- `tests/snd-dsp-test` — candidate `make -C tests/snd-dsp-test test` in an assigned checkout.
- `tests/sound-music-test` — resident engine/bank and explicit four-layer cases;
  `make test sanitize layer-test layer-sanitize`. Shared lookup budget, no-self-steal
  and partial cancellation/failure are host evidence, not physical retirement.
- `tests/sound-music-live-test` — actual firmware backend/guards/clock and explicit
  host owner; `make test sanitize host-test host-sanitize`. Fake MMIO/transport
  is distinct from target execution; retained leases are not physical retirement.
- `tests/sound-port-test` — actual software allocator/port admission tests (`make test`).
- `arm/aica_music.c` and `arm/aica_music_wire.c` — ordered mix events and activity snapshots. Bound writes use `ASQL_MIX` through the sequence owner. Check future and live routing with `music-live` and `sequence-live`.
- `utils/aica-music-client` — explicit private live owner/client; retained physical
  pool and bank ownership, no automatic reset/shutdown or natural completion.
- `utils/aica-bank-tool` — host authoring (`make test`); `native/` provides
  `make test sanitize upload-test upload-sanitize`. Mocked host services are not
  hardware transfers; native links and exact emulator readback are separate gates.
- `tests/sound-stream-test` — candidate `make -C tests/sound-stream-test test` in an assigned checkout.
- `tests/stereo-sq-test` — candidate `make -C tests/stereo-sq-test test` in an assigned checkout.
- `tests/adx-test` — candidate `make -C tests/adx-test test` in an assigned checkout.
- `tests/adx-pipe-test` — candidate `make -C tests/adx-pipe-test test` in an assigned checkout.

Target/example directories (source the assigned checkout's environment and inspect its Makefile before building):

- `examples/dreamcast/sound/spu-lifetime`
- `examples/dreamcast/sound/port-reservation` — software ownership only; no playback.
- `examples/dreamcast/sound/music-layers` — original four-layer fixture with
  coherent sample-address snapshots, sustain/release and retained ownership.
- `examples/dreamcast/sound/music-live` — original explicit MIDI fixture; retains
  played bank and pool after logical quiesce, then remains alive.
- `examples/dreamcast/sound/sequence-resources` — original ASQ publication, query,
  drop and cancelled-upload fixture; no sequence playback or physical samples.
- `examples/dreamcast/sound/sequence-live` — original playback/pause/continue/chain
  fixture; CPU program retirement is separate from retained tone/pool ownership.
- `examples/dreamcast/sound/channel-sync`
- `examples/dreamcast/sound/stream-service`
- `examples/dreamcast/sound/dsp-control`

These are entry points, not a request to run all tests or a claim of success.
Build only in an assigned isolated checkout. Record the exact compiler/flags,
revision and result. Separate host, target-link, emulator and hardware evidence.

## Known gate and task handoff

Ordinary queue suspension leaves resident music and sequence services running.
Program load/clear use the separate ARM service gate. Test pause, timeout,
late acknowledgment and resume with `tests/sound-init-test` and
`tests/sound-observation-test`. Use the `music-live` example's `dsp` target
for the combined path. A claimed pool excludes incoming and outgoing programs
with DSP memory instructions. Service acknowledgment does not establish
physical DSP-work or sample retirement.

No imported proprietary banks/firmware. Host decoding and command models are not listening tests or physical sound-RAM DMA proof.

Before editing, state the bounded bug/feature, file scope, owning checkout,
related decision IDs in `notes.md`, and interface partners. On completion or
interruption, update the assigned private handoff with evidence, remaining dirty
work and one next action. Propose central decision/changelog updates to
integration; do not silently rewrite another subsystem's contract.
