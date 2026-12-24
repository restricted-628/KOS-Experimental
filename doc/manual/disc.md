# G1 and optical media

[Manual](../README.md) · [Previous · Filesystems and modules](storage.md) · [Next · DMA, G2 and bridge memory](transfer.md)

For ordinary files, open `/cd` through [ISO9660](../../kernel/arch/dreamcast/include/dc/fs_iso9660.h). For known contiguous sectors, use a [sector range or stream session](../../kernel/arch/dreamcast/include/dc/cdrom.h). Use the [direct packet driver](../../kernel/arch/dreamcast/include/dc/gdrom_direct.h) when the application needs device-specific control. The drive and [ATA](../../kernel/arch/dreamcast/include/dc/g1ata.h) share one controller.

## Pick the medium and destination

Both ISO9660 backends select the high-density table of contents for recognized GD-ROM media. CDs and CD-Rs use the low-density area. Track-number CDDA uses the low-density TOC. A TOC selection alone cannot establish that a particular drive or emulator can read the data.

Check the [media identification example](../../examples/dreamcast/cdrom/media-recognition) before debugging a failed file lookup. To compare transports, select the BIOS backend before the first mount attempt in a separate run. Changing a file path does not switch the backend.

## Request completion

```c
int cdrom_request_wait(cdrom_request_t *request, uint32_t timeout,
                       cdrom_request_status_t *status);
```

The caller supplies a live request and optionally a status destination. The timeout is in milliseconds. Zero waits without a deadline.

| Observation | Meaning and action |
| --- | --- |
| Wait returns `-1` | Check the arguments and deadline. Keep the request and buffer live. |
| Wait returns `0` | Inspect `status.state` and `status.error` to determine command success. Check the BIOS result on the BIOS path. |
| Callback registered | Use `cdrom_request_wait_callback()` from a permitted thread before destruction. The callback may still use the data after the command is terminal. |
| Cancellation requested | Wait for driver cleanup. Check the final status and callback before `cdrom_request_destroy()`. |

Use [direct asynchronous reads](../../examples/dreamcast/cdrom/direct-async) for a complete request, [sector range](../../examples/dreamcast/cdrom/sector-range) for bounded access and [recovery](../../examples/dreamcast/cdrom/direct-recovery) for the failure path. For device destinations read [DMA ownership](transfer.md) first.

**Common lookups**

[Sector formats and compatibility boundaries](#sector-formats-and-compatibility-boundaries) · [Address and length rules](#address-and-length-rules) · [Cancellation, timeout, and diagnostic aborts](#cancellation-timeout-and-diagnostic-aborts) · [Staged streaming](#staged-streaming) · [ISO9660 integration](#iso9660-integration)

## Detailed reference

- [Disc backend selection](#disc-backend-selection)
- [Shared G1 bus ownership](#shared-g1-bus-ownership)
- [Direct GD-ROM DMA invariants](#direct-gd-rom-dma-invariants)
- [Transfer examples by destination](#transfer-examples-by-destination)

## Disc backend selection

The generic interfaces select the following backends.

| Entry point | Default | Explicit BIOS selection |
| --- | --- | --- |
| `/cd` reads, metadata, async reads, staged sessions, preseek | Direct SPI/Holly | `fs_iso9660_set_backend(FS_ISO9660_BACKEND_BIOS)` before the first mount attempt |
| Cached media sampling | Direct SPI | Follows the `/cd` selection |
| `cdrom_sector_range_open` | Direct, 2048-byte Mode-1 sectors | `cdrom_bios_sector_range_open` |
| `cdrom_stream_session_start` | Direct, 2048-byte Mode-1 sectors | `cdrom_bios_stream_session_start` |
| `cdrom_seek_async` | Direct SPI seek | `cdrom_bios_seek_async` |
| `cdrom_cdda_get_status`, `cdrom_cdda_get_status_async` | Direct SPI Q-channel query | `cdrom_bios_cdda_get_status`, `cdrom_bios_cdda_get_status_async` |
| `cdrom_get_status`, `cdrom_read_toc` | Direct SPI status/TOC query | `cdrom_bios_get_status`, `cdrom_bios_read_toc` |
| `cdrom_read_sectors`, `cdrom_read_sectors_ex`, `cdrom_read_sectors_async` | Direct PIO/DMA with captured generic format | Corresponding `cdrom_bios_read_sectors*` APIs |
| `cdrom_change_datatype` | Generic direct-read format selection | `cdrom_bios_change_datatype` |
| `cdrom_reinit`, `cdrom_reinit_ex`, `cdrom_set_sector_size` | Direct post-boot reset/probe and format selection | Corresponding `cdrom_bios_*` APIs |
| `cdrom_get_subcode` | Direct SPI subcode query | `cdrom_bios_get_subcode` |
| `cdrom_cdda_play`, `cdrom_cdda_pause`, `cdrom_cdda_resume`, `cdrom_spin_down` | Direct SPI playback/drive control | Corresponding `cdrom_bios_*` APIs |
| Staged streaming | `cdrom_stream_session_start` and request/session lifecycle | `cdrom_bios_stream_session_start`, or legacy `cdrom_bios_stream_*` |

The raw constructors do not inherit the filesystem's selection or the BIOS
sector-size setting. Use the format-selecting `gdrom_direct_*` constructors
for Mode-2 Form-1. Direct staged sessions require nonzero startup and idle
timeouts and a sector count from 1 to 65535. The named BIOS constructor retains
the previous sector-size and zero-startup-timeout behavior.

There is no automatic fallback to the BIOS server after a direct failure.
Backend selection for `/cd` locks on the first mount attempt, as before.
Shutting down and reinitializing the filesystem restores the direct default.
Enum values are unchanged; zero still means an explicit BIOS selection, not
"use the default".

Seek and typed CDDA queries likewise do not inherit `/cd` selection. Direct
async calls require a nonzero timeout; the explicit BIOS calls retain zero
for no timeout. The synchronous typed query uses a 10000 ms primary-command
timeout (bounded recovery may take additional time) and preserves the common
`ERR_*` return vocabulary, including atomically captured drive sense. Use
`gdrom_direct_cdda_get_status` when a custom timeout or raw trace is needed.
The BIOS-only internal seek helpers used by explicitly selected BIOS ranges
and filesystem descriptors are unchanged.

Drive status and TOC also use a 10000 ms primary-command timeout and remain
independent of `/cd` selection. Status preserves its actual legacy `0`/`-1`
return convention (not the `ERR_*` enum), permits either output to be NULL,
and sets supplied outputs to -1 on failure, even if the direct diagnostic
transport decoded a payload before CHECK. It requires thread context; the
bounded G1 command path rejects interrupt-context calls with `EPERM`.
TOC retains `ERR_*` results and both density-area choices. The explicit BIOS
filesystem mount and BIOS-reference/reuse examples call the named BIOS
versions, so their selected transport is not changed by these defaults.

Both `/cd` backends select the high-density TOC for a recognized `CD_GDROM`
and the low-density TOC for CDs. Both use the last present data track.
CONTROL bit 2 identifies data even when recording or copy flags are set.
An entry with a 24-bit FAD of 0xFFFFFF is absent.
Direct SPI uses the final media probe.
BIOS uses its own status after reinitialization and defaults to the CD area
if status is unavailable. A failed TOC read does not retry the other area.
Track-number CDDA remains low-density only. Explicit TOC queries retain
their area argument. Access depends on drive recognition of the medium.
Raw caller-supplied FAD APIs retain their existing contracts: no arbitrary
numeric sector cutoff, per-read media probe, or new BIOS fallback is introduced.

Raw subcode and playback controls also use direct SPI, independently of `/cd`,
with 10000 ms primary-command timeouts plus bounded recovery and `ERR_*`
results. Subcode output is only valid on success. Play retains repeat-count
saturation at 15 (infinite), but now rejects invalid modes/ranges with
`ERR_SYS`/`EINVAL`. The named BIOS play call retains the legacy invalid-mode
successful no-op and unbounded wait. Explicit BIOS typed CDDA status uses the
named BIOS subcode query; it does not cross into the direct driver.

### Sector formats and compatibility boundaries

The BIOS side of sector reads and format selection now has explicit names:
`cdrom_bios_read_sectors`, `cdrom_bios_read_sectors_ex`,
`cdrom_bios_read_sectors_async`, `cdrom_bios_change_datatype`,
`cdrom_bios_reinit`, `cdrom_bios_reinit_ex`, and `cdrom_bios_set_sector_size`.
Their generic counterparts now use direct transport. Boot setup, BIOS
filesystem/range paths, and BIOS read-reference examples use explicit functions
and retain their selected backend.

Generic format state is independent of the BIOS mode and explicit direct API
arguments. Supported cooked layouts are DATA_AREA/2048 with track type 1024
(Mode-1) or 2048 (Mode-2 Form-1); full raw is WHOLE_SECTOR/2352 with track type
0. DEFAULT part selects the corresponding layout, and size -1 means 2048.
Cooked track type -1 performs a direct readiness probe only during selection,
choosing Mode-2 Form-1 for CD_CDROM_XA and Mode-1 otherwise, preserving the
legacy selection rule. Raw track type -1 means any type without a probe.
Unsupported combinations fail with ERR_SYS/ENOTSUP before probing/resetting.
Failed selection preserves the old format. Successful boot-time BIOS setup
seeds the generic format once; before initialization it defaults to Mode-1.
After a media change, callers must select/reinitialize again.

Generic synchronous reads use one 10000 ms execution deadline. Generic async
reads capture the format at submission and require a nonzero timeout; unlike
the old BIOS alias, zero is now rejected with EINVAL. The explicit BIOS async
API retains zero-as-unlimited. Raw DMA requires even counts; deliberate PIO
selection supports odd counts. No read performs automatic format probing,
mode mutation, or transport fallback.

Generic reinitialization validates the format before the direct SPI reset and
uses the resulting readiness status for automatic selection, without a second
probe. A 10000 ms primary deadline plus bounded recovery applies. Media-state
errors are propagated even when reset transport succeeded. Format publication
occurs only on success, although failure may still have changed hardware state.
Callers must serialize reset/reinitialization against reads and streams on
both backends; G1 ownership does not make a multi-command read atomic.

BIOS sector-size bookkeeping now changes only after the firmware accepts a
mode update. Failed automatic track-type queries stop before submitting any
mode change. Callers must still serialize mode changes against outstanding
BIOS reads/streams, including requests waiting in the queue; command-level G1
ownership does not make global sector-mode changes safe for queued reads.

### Direct SPI packet controls

Use `<dc/gdrom_direct.h>` for packet-level operations. Ordinary direct reads
accept ranges larger than a command. KOS batches PIO and RAM/VRAM DMA in
groups of up to 128 sectors (256 KiB cooked). This scheduling choice gives
other G1 clients a turn. If latency matters, issue smaller requests.
In PIO, the 16-bit byte count describes one data phase. A single command
can have multiple phases.

For a specific sector layout or pre-read location, `gdrom_direct_read_fields`
submits one PIO command and holds G1 until completion or recovery. Set
`gdrom_spi_read_params_t` with a FAD or binary MSF point, expected format,
field mask and count. A zero `next` selects `CD_READ` (24-bit count). A nonzero
`next` selects `CD_READ2` (16-bit count) and tells the drive where to pre-read.
Keep both points inside the program area. Use contiguous fields or
`GDROM_SPI_SELECT_OTHER` for all 2352 bytes. CD-DA always returns 2352 bytes.
Check `result.transferred` before interpreting variable-length data.

`gdrom_direct_seek_msf` and `gdrom_direct_cdda_play_msf` accept binary
`0xMMSSFF` points. Before calling `gdrom_direct_open`, stop outstanding
work and unmount the disc. A top-loading drive can stay busy until the
user opens the lid. Reinitialize after changing discs.

For one DMA command use `gdrom_direct_read_fields_dma` with the same
parameters and the **exact** byte count. Both the address and length must be
32-byte aligned. A count of zero still selects DMA in the drive Features
register. The host polls for command completion without starting Holly.
On a short transfer check the saved sense for a drive error before retrying.
For unknown track layouts use PIO first. The low-level calls
hold G1 for the whole command and do not impose the 128-sector scheduler
limit. The buffer, hardware and drive still constrain individual transfers.

Flycast 2.7 stopped on an internal assertion when tested with a zero-sector
DMA `CD_READ`. Skip empty reads in applications targeting that emulator.
The field API preserves the zero-count command defined in CDIF section 7.3.
The ordinary batched read APIs require a positive sector count.

| SPI packet | Direct API or behavior |
| --- | --- |
| TEST_UNIT | `gdrom_direct_test_unit` checks readiness. A probe also interprets media changes. |
| REQ_STAT | `gdrom_direct_get_status` includes the retry maximum, cleared on read. `gdrom_direct_sample_state` samples only the state and disc-format register twice while idle. |
| REQ_MODE, SET_MODE | `gdrom_direct_get_mode` and `gdrom_direct_set_mode` manage speed, standby, continuous reading, ECC and retry settings. `gdrom_direct_set_mode_window` writes a validated slice. |
| REQ_ERROR | Inspect the failed operation's saved sense before issuing another command. `gdrom_direct_get_error` consumes pending sense. Compare `(asc << 8) \| ascq` with `GDROM_SPI_ASC_*` alongside the sense key. |
| GET_TOC, REQ_SES | `gdrom_direct_read_toc` selects either density. `gdrom_direct_get_session` accepts 0 for the summary or 1–99 for a session. |
| CD_OPEN | `gdrom_direct_open` requests opening. Closing a retail lid is manual. |
| CD_PLAY, CD_SEEK, CD_SCAN | `gdrom_direct_cdda_*` handles playback ranges, repeat, resume, stop, pause and scanning. `gdrom_direct_seek` uses FAD. MSF uses binary minutes, seconds and frames. |
| CD_READ, CD_READ2 | Field reads use PIO or DMA. Staged sessions use CD_READ2 with a sequential hint. |
| GET_SCD | `gdrom_direct_get_subcode` returns raw P–W (100 bytes), processed Q (14), catalog (24) or ISRC (24). `gdrom_direct_get_code` checks availability and returns the current code. |

`gdrom_direct_query` requests a response window. Its allocation is an upper
bound. Check `result.transferred` before using the returned data. Status and
mode windows start at even offsets. Audio completion and error reports can
disappear after one query. Save them when observed. Only Q frames with ADR 1
carry position data. A moved pickup may temporarily have no valid ISRC.

### Task-file commands

These commands select the GD master under the same G1 lock as disc I/O.
Use a nonzero millisecond timeout. Quiesce other users before drive diagnostics,
mode changes or reset. Keep the default settings for ordinary disc reads.

| Operation | Behavior |
| --- | --- |
| `gdrom_direct_identify` | Reads the 80-byte drive record using PIO and terminates the three ASCII fields for C callers. |
| `gdrom_direct_diagnose` | Check the returned diagnostic code even when the command succeeds. Only `GDROM_SPI_DIAG_OK` means the drive passed. |
| `gdrom_direct_nop` | Issues an idle NOP. Only the active PIO owner can use NOP to abort on cancellation or timeout. A busy drive after abort enters bounded reset recovery. |
| `gdrom_direct_reinitialize` | Issues SPI soft reset and probes the drive. Legacy ATA SRST is unused. |
| `gdrom_direct_set_transfer_mode` | Selects default PIO, flow-controlled PIO 0–4 or multiword DMA 0–2. The direct driver remembers the DMA choice and programs Holly before the transfer. Single-word and pseudo-DMA are unsupported. |
| Packet command | The transport sends the 12-byte command body and handles status, PIO data phases or DMA retirement. |

### Ordinary direct reads

The direct path has an explicit per-call format contract for cooked/raw sectors.
Queued reads capture their format rather than depend on a later mode change.
The synchronous `gdrom_direct_read_sectors` PIO entry point now also accepts
`GDROM_DIRECT_SECTOR_RAW2352`: complete 2352-byte sectors without subchannel
data, into a two-byte-aligned destination. Large PIO reads are split into
commands of at most 128 sectors, including odd raw tails, with one
absolute deadline and G1 release between commands. Format selection
is explicit per call, independent of the BIOS mode. Short transfers fail with
`EPROTO`; excess data is drained without overrunning the destination and fails
with `EMSGSIZE`. No commands after the failure are issued; earlier output
is retained and the transport record accumulates the transferred byte count.
Other diagnostic fields describe the last command attempted. Buffer-size,
pointer-wrap, and FAD-span validation precede all I/O. There is no allocation
or automatic backend switch.

`gdrom_direct_read_sectors_pio_async` now provides the same arbitrary-count
PIO read as an explicit queued choice, including odd RAW2352 counts and
two-byte-aligned buffers. Format and counts are copied at submission. Its
execution deadline excludes initial queue residence; cancellation follows
the polled transport's checks and bounded recovery. G1 releases between
commands, but PIO occupies the request worker for the whole operation rather
than requeueing like DMA chains. No payload staging or other transport is
used. Request progress counts copied bytes after each command attempt, while
the cumulative transport trace also includes excess bytes drained on error.
The result remains untouched on pre-execution cancellation or admission failure.

Direct DMA accepts RAW2352 for even counts, with a
32-byte-aligned destination and exact sectors * 2352 byte accounting. This
applies to synchronous/queued RAM or PVR destinations and leased GAPS SRAM.
The queued executor captures format and byte counts at submission and uses
that same size for the execution-time lease claim. GAPS operations remain
limited to sixteen sectors. Synchronous RAM/PVR reads split larger ranges into
bounded commands without allocating queue or staging state. The full range is
validated before I/O; one absolute deadline covers the read and G1 waits.
G1 is released between commands, so other disc operations may interleave.
The result's `transferred` field is cumulative (including partial failures),
while the remaining fields describe the last attempted command. No later
command is issued after failure. Normal queued RAM/PVR reads can
span multiple commands. Each transfers up to 128 sectors and requeues at
the tail afterward. One chain deadline starts at first execution and includes
time spent waiting between segments. Initial queue residence is not charged.
The complete destination and FAD span are checked at admission. One small
metadata record is reclaimed before terminal publication; no payload staging
or per-segment allocation is used. Request status is cumulative; an optional
transport trace describes the last hardware command executed. Two raw sectors occupy
4704 bytes, an exact multiple of 32; odd counts are rejected before submission
or G1 ownership. There is no padding, extra sector read, hidden temporary
buffer, or PIO fallback. Explicit PIO remains available for odd raw counts.

Ranges and staged sessions remain cooked-only. The internal direct-chain
constructor now accepts raw pairs and verifies every segment's exact wire
count against its byte accounting, including requeued segments.
Odd raw DMA remains explicitly unsupported (`EINVAL`), with no implicit PIO
tail or extra-sector read. Applications needing odd raw counts can deliberately
select synchronous or queued PIO. Generic reads retain this DMA restriction.
Explicit BIOS APIs accept
configured raw layouts, which must not be silently reinterpreted as cooked.

### Legacy streaming migration (intentional API break)

The five old singleton `cdrom_stream_*` calls and `cdrom_stream_callback_t`
are removed, not retained as BIOS aliases. Existing programs must deliberately
choose BIOS by adding the `bios_` prefix, or migrate to direct sessions:

| Removed call | Direct-session replacement | Explicit legacy BIOS call |
| --- | --- | --- |
| `cdrom_stream_start` | `cdrom_stream_session_start`, then `cdrom_stream_session_wait_ready` | `cdrom_bios_stream_start` |
| `cdrom_stream_request` | `cdrom_stream_session_transfer_async` | `cdrom_bios_stream_request` |
| `cdrom_stream_progress` | `cdrom_request_get_status` / `cdrom_stream_session_get_status` | `cdrom_bios_stream_progress` |
| `cdrom_stream_set_callback` | Per-transfer `cdrom_request_callback_t` argument | `cdrom_bios_stream_set_callback` |
| `cdrom_stream_stop` | Cancel, wait, and destroy requests/session | `cdrom_bios_stream_stop` |

This is not a signature-only conversion. Direct sessions use explicit finite
sector counts (1..65535), cooked Mode-1/Mode-2 Form-1 formats, nonzero start/idle
timeouts, 32-byte-aligned DMA buffers and sizes, request objects, and callbacks
dispatched in thread context. They do not reproduce legacy PIO streaming,
firmware count sentinels, global callbacks, raw streaming, or progress conventions.
For direct PIO use `gdrom_direct_read_sectors` or
`gdrom_direct_read_sectors_pio_async`. An explicit BIOS stream still uses its
configured BIOS sector format; its callback type is now
`cdrom_bios_stream_callback_t`.

`examples/dreamcast/cdrom/stream` demonstrates the direct lifecycle;
`stream-bios` retains the explicitly named BIOS PIO/DMA demonstration. The
BIOS-selected ISO9660 streaming path and request-worker takeover helper use
the named BIOS calls, preserving their transport rather than crossing into
a direct session. No implicit compatibility macro or symbol hides this choice.

All ordinary convenience defaults covered above now use direct transport.
Raw `cdrom_exec_cmd[_timed]`, `cdrom_request_submit`, and `cdrom_abort_cmd`
remain low-level BIOS command-server interfaces: their command numbers and
parameter blocks are firmware contracts, not backend-neutral operations.

Boot-time drive authorization/initialization is also unchanged. Direct runtime
I/O is not a replacement for the boot ROM. The direct transport remains
experimental pending physical-drive timing, recovery, and media validation;
making it the default does not prove those properties.

## Shared G1 bus ownership

The optical drive and the optional ATA slave share one controller, one selected
task-file device, one Holly DMA engine, and the same completion/error events.
Treating their locks and interrupt handlers as separate resources allowed one
driver's initialization or teardown order to replace the other's handler.

The driver uses one private `g1_bus` arbiter and moves the existing
BIOS-backed disc and ATA paths onto it. Their public APIs and default transport
remain unchanged.

### Controller claim

`g1_bus_lock()`, `g1_bus_trylock()`, and `g1_bus_lock_timed()` serialize the
controller, selected device, task-file registers, and DMA registers as one
claim. An interrupt-context call never blocks: the IRQ-safe lock only succeeds
when ownership is immediately available, while timed acquisition is restricted
to thread context.

Releasing the bus on a retail system restores the optical drive as the selected
master. A device change waits until Holly DMA is inactive and neither `BSY` nor
`DRQ` is asserted. Timed callers receive `ETIMEDOUT`; an interrupt-context
device change refuses to wait and returns the historical sentinel value.

Every migrated legacy call checks acquisition failure before touching the
controller. In particular, a failed claim can no longer be mistaken for a
successful timeout or ignored by a BIOS-backed operation.

A timed-out BIOS command keeps G1 through its abort/reset sequence. It does
not unlock and reacquire around cleanup, which could let a competing command
replace the shared command handle before the abort reaches the firmware.

### DMA event routing

The arbiter exclusively claims normal completion plus the three G1 DMA fault
events when its first client registers. Each client supplies a small
interrupt-context predicate. Clients are consulted in registration-slot order,
and the first client returning true consumes the event. The final client
release returns all four exclusive claims.

The BIOS-backed disc and ATA drivers now register predicates rather than
replacing one another's ASIC handlers. Both distinguish a normal completion
from overrun, illegal-address, and access-during-DMA faults. Fault events stop
Holly DMA, terminate the active operation as an I/O failure, and do not continue
an ATA chain or service the command server as though completion succeeded.
Blocking DMA keeps G1 ownership after the IRQ wake until the caller has
acknowledged terminal task-file status; nonblocking DMA releases ownership from
its completion handler.

A separate temporary claim is available internally for command-INTRQ users. It
supports mask and unmask operations while preserving exclusive ownership, so a
level-backed interrupt can be acknowledged safely in thread context.

### Fail-closed state

If a transport cannot quiesce the shared DMA engine, it may call
`g1_bus_mark_faulted()`. The latch wakes the current ownership chain and makes
all later lock attempts fail with `EIO` until reboot. Unlock after the latch
does not publish a second ownership token. This prevents later clients from
interpreting an available semaphore as proof that the hardware is safe.
If IRQ-context release cannot restore the optical master because the slave
or DMA is still busy, it also latches this fault and returns `EIO`; it cannot
wait in the interrupt and must not publish a successful handoff.

### Resource cost

The arbiter adds one static semaphore, four DMA-client slots, four event claims,
one command client, and device/fault bookkeeping. It allocates no heap memory,
creates no thread, reserves no transfer buffer, and performs no periodic work.

## Direct GD-ROM DMA invariants

### Status and scope

The direct backend is experimental. It provides post-boot access to the
Dreamcast optical drive without using the BIOS GD command server for each
operation.

For media selection, see [Disc backend selection](#disc-backend-selection).

### Ownership

All GD-ROM, G1 ATA, BIOS CD-ROM, direct packet, PIO, and GD-DMA operations
share `g1_bus` ownership.

- A caller must own G1 before selecting a device or touching shared task-file
  state.
- Ownership spans the complete command lifetime, including DMA completion,
  cache maintenance, error collection, and recovery.
- No path may continue after `g1_bus_lock*()` fails.
- A latched G1 fault fails future ownership attempts with `EIO` until the
  subsystem is safely reinitialized.
- The optical drive is the master device; the external ATA path remains the
  slave-device client.

Releasing ownership while GD DMA is active permits another G1 client to touch
the bus during a transfer. That is a subsystem fault, not a recoverable queue
collision.

### Command and DMA sequencing

A direct DMA read follows this order:

1. Validate the FAD, sector count, destination, alignment, and addressability.
2. Acquire G1 ownership and select the optical-drive device.
3. Ensure no prior DMA operation remains active.
4. Prepare the destination cache state.
5. Submit the packet command and reach its data phase.
6. Program the GD-DMA protection, destination, length, direction, and enable
   state in the required order.
7. Start DMA only after every preceding register is coherent.
8. Wait for terminal DMA and command state without polling the firmware server
   concurrently from thread and interrupt contexts.
9. Disable and quiesce DMA before releasing G1.
10. Invalidate the completed destination range before publishing completion.

The implementation must never rewrite destination or length registers while a
transfer is active.

### Address and length rules

Main-RAM spans are sized from `HW_MEMSIZE`, not a fixed 16 MiB limit. Both
the canonical physical image at `0x0c000000` and the existing index-mirror
image at `0x0e000000` use that size. A single request may not wrap between
the images. Retail/development board type continues to govern VRAM capacity;
adding main RAM does not increase VRAM. Software bounds tests do not establish
physical upper-bank GD-ROM DMA correctness on a modified console.

- Ordinary direct DMA destinations must be 32-byte aligned system RAM, PVR RAM, or a
  range inside an explicitly supplied bridge-SRAM lease.
- For retail AICA assets, `gdrom_direct_load_aica` **allocates** the entire
  unpublished destination, DMA-loads it without staging and returns the
  sound offset only on success. This loading-phase operation is not a
  general pointer target or an upload into an existing sound allocation.
  Exclude allocator reset/shutdown, raw G2 initiators and latency-sensitive
  service. Never target playing or DSP-owned samples.
  One deadline of 1–500 ms covers all commands in a load. Each masks normal
  IRQs for its GD data phase, then checks GDST and the SH-4/G2/AICA write
  buffers before restoring IRQs. A stuck engine or posted write takes the
  nonreturning DMA halt path. See the direct-aica example.
- Async loads and fills pin the unpublished wave allocation at submission.
  A direct READ2 session can drain 1–16 complete data sectors per request
  into the next contiguous part of a reservation. Use ordinary RAM for a
  partial file tail. Only successful retirement advances the loaded prefix.
  Wait for the terminal result after cancellation and for callback return
  before destroying the request. Each transfer keeps the same IRQ and
  FIFO restrictions. Real-time refill deadlines remain unverified.
- The opt-in `snd_gdstream` player uses a private write window inside the
  synchronous sound callback. Only the inactive half is eligible. Both stereo
  channels must have fresh positions outside that half. The GD worker checks
  the playback deadline with the full FIFO retirement budget subtracted.
  Each READ2 command releases G1 after one bank. A missed window stops the
  channels before re-priming. Public reservation rules are unchanged.
- System RAM receives cache invalidation before and after DMA. For PVR RAM
  and bridge SRAM, use uncached CPU aliases and keep the span free of cached
  lines through other aliases.
- The documented 8 MiB PVR images at physical `0x06000000` and `0x07000000`
  resolve to the corresponding 64-bit and 32-bit canonical DMA apertures.
  The entire destination span must fit within one image. Images and canonical
  addresses share the same allocation, and the two access layouts can touch
  overlapping bytes. Retain the underlying PVR allocation through completion
  and any callback that uses it.
- With the MMU enabled, destinations must use a direct P1/P2 alias; translated
  P0/P3 mappings are rejected rather than masked into an unrelated range.
- A bridge-SRAM lease is claimed during execution through GD-DMA retirement;
  queued admission does not pin it. The caller must retain the lease and leave
  the destination untouched through request completion and any callback use
  (through await completion for the fiber adapter). Another
  G1/G2 transfer anywhere in that window begins only after the claim retires.
  NETWORK ownership does not prohibit G1 DMA: the network owner may authorize
  it through its lease, while separately coordinating NIC access to the buffer.
  Independent staging cannot acquire the bridge from that owner. See
  [GAPS ownership](transfer.md#gaps-bridge-ownership).
- Cache aliases are normalized before programming the physical destination.
- Arithmetic uses subtraction-based bounds checks so address and length sums
  cannot wrap.
- Zero-length transfers are rejected before hardware access.
- Each ordinary RAM or VRAM read command transfers at most 128 sectors, bounding
  continuous G1 ownership. `gdrom_direct_read_sectors_dma` splits larger
  RAM/VRAM ranges internally, releasing G1 between commands under one absolute
  deadline that includes G1 waits and time between commands.
- `gdrom_direct_read_sectors_dma_async` requeues larger reads at the queue tail
  between commands. Its shared deadline starts at first execution and includes
  subsequent queue time; initial queue residence is excluded. Bounded recovery
  can take additional time for either API.
- `gdrom_direct_read_sectors_dma_gaps` and its `_async` form remain bounded to
  one command of at most sixteen sectors, fitting the lease's available byte
  span. Callers must divide larger GAPS operations. Raw 2352-byte DMA reads
  require even sector counts for an exact 32-byte-aligned transfer length.
- The transport result reports bytes actually transferred before completion
  or failure.
- Requested payload, useful data, and physical I/O remain separate counters
  in asynchronous status.

### Cache coherency

Cache maintenance brackets every cacheable DMA destination:

- invalidate immediately before the command while G1 ownership is held; and
- invalidate again after DMA has stopped and before terminal status is visible.

If DMA cannot be proven stopped, cleanup must not invalidate a range that the
engine may still be writing or return its destination to the caller.

Uncached/P2 destinations bypass cache operations but retain all alignment,
range, ownership, and completion rules.

### Interrupt rules

The shared G1 layer owns the command and DMA interrupt vectors and dispatches
registered clients.

- Interrupt handlers acknowledge hardware and record bounded completion state.
- Interrupt clients wake only the thread which owns the direct command.
- Stale interrupt state is matched against the active DMA operation before it
  can terminate anything.
- Application callbacks normally run on the isolated callback worker. The
  request layer has an exceptional inline fallback if that worker is absent;
  callback-thread isolation is not unconditional on that teardown path.
- Access-during-DMA, illegal-address, and overrun conditions are terminal bus
  faults unless safe quiescence is established.

### Cancellation, timeout, and diagnostic aborts

- Every public transport operation requires a nonzero timeout.
- Queued requests cancel without touching hardware.
- Active cancellation wakes the DMA owner and enters bounded recovery.
- The controlled DMA diagnostic can force an abort after starting Holly.
- A failed stop proceeds to bounded recovery.
- A timeout never becomes an unbounded wait during cleanup.
- Transfer accounting includes only bytes observed before the terminal state.

Terminal request status follows transport cleanup and driver finalization, but
an application callback may still be pending or running. `cdrom_request_wait`
waits for terminal status; `cdrom_request_wait_callback` also waits for callback
return. `cdrom_request_destroy` returns `EBUSY` until both have finished. Keep
callback context and any buffers or leases it uses alive through that return;
cancellation alone permits no reuse. The fiber adapter pumps this retirement
before waking an awaiter; see [targets and scheduling](#transfer-examples-by-destination).

### Recovery

Recovery is deliberately conservative:

1. Stop issuing new hardware operations.
2. Attempt to disable and quiesce GD DMA.
3. Collect command and drive error state when safe.
4. Soft-reset and reprobe the post-boot drive when permitted.
5. If Holly DMA remains active after the bounded stop wait, disable interrupts
   and the watchdog, mark G1 faulted, and halt without returning. No destination,
   GAPS DMA claim, callback context, or stream storage is released. This applies
   to one-shot reads, stream-transfer failures, and stream teardown.

The fatal path deliberately does not call the ordinary panic/abort routines:
they can return to a loader, which could reuse memory still owned by DMA. It
also avoids logging through potentially blocking or loader-backed services.
The application freezes and requires a manual reset; halting the CPU does not
itself prove that DMA stopped. Errors and cancellations remain recoverable when
DMA stops successfully. A failed drive-command recovery with DMA already idle
still faults G1 and returns an error, rather than taking this fatal path.

The direct backend does not attempt cold-boot optical-drive authorization.

### Staged streaming

A staged session owns the drive while read-ahead data remains in the drive
buffer. Transfers from that buffer use ordinary request objects.

- Every session requires a nonzero idle timeout.
- The timeout bounds application-controlled ownership of G1.
- A closing flag orders timeout/cancellation against concurrent transfer
  publication.
- Transfers bypass the normal command queue because the session already owns
  the drive.
- Session state and transfer progress remain separate.
- Ordinary direct transfers accept system RAM. Use the dedicated AICA
  transfer API with a reservation for wave RAM. Staged sessions do not
  support VRAM or GAPS destinations.
- The optional `fiber_disc_stream_*` adapter lets a child await readiness,
  transfers and terminal retirement while its owner pumps and dispatches.
  Its terminal await also drains adapter transfer callbacks and waits for
  nonblocking session destruction. Read and stream handles still require
  explicit release; do not await other queued disc work while retaining G1.

### ISO9660 integration

The `/cd` filesystem selects one physical backend before its first mount
attempt and keeps that selection fixed until shutdown. Open descriptions and
in-flight requests therefore cannot cross between BIOS and direct transports.

- Whole-sector reads are divided into the same bounded physical commands as
  arbitrary-byte reads and requeue between segments.
- Partial sectors and unaligned destinations use one 32 KiB bounce workspace.
  It is allocated only by the first request which needs it. The serialized
  request worker copies each completed bounce segment into its caller buffer
  before another request can reuse the workspace.
- Async finalizers update descriptor state before terminal completion becomes
  visible. Read adapters without a user callback release their retained file
  description and metadata there; those with a callback retain them until that
  callback returns.
- To keep a directory resident across cache evictions, open it with `O_DIR`,
  allocate its reported byte size and call `fs_iso9660_load_directory(fd, buf, size)`.
  Keep the storage unchanged until `fs_iso9660_load_directory(fd, NULL, 0)`
  succeeds or the last reference closes. Path lookup and iteration on that handle
  share the image. A media change or `fs_iso9660_remount()` invalidates old handles.
- `fs_iso9660_read_boot_header()` copies the mounted session's first 256 bytes.
  Check the IP.BIN signature before interpreting the fields. For a disc swap,
  use the media event handler to signal the game and remount in thread context.
- `fs_iso9660_set_read_callback()` supplies a default for async byte and sector
  reads on one open file. An explicit callback takes priority. Wait for callback
  retirement before freeing its context, including after cancellation or close.
- Managed directory snapshots retain at most 128 KiB. Each in-flight prefetch may also
  own a transient, sector-rounded image of up to 128 KiB until installation.
- Snapshot identity includes the media generation as well as extent and size.
  Reset or media change clears the list and advances that generation.
- The media-monitor thread is started by the first real `/cd` mount attempt,
  so programs which never use the filesystem reserve no monitor stack.

### Validation requirements

Before a direct-backend change is accepted, it must pass:

- the host packet/response vector test;
- a full warning-clean KOS build;
- direct status and readiness diagnostics;
- bounded PIO reads compared byte-for-byte with the BIOS backend;
- aligned DMA reads with destination guards;
- cancellation, timeout, forced-error, and post-recovery reuse checks;
- BIOS/direct coexistence tests through shared G1 ownership;
- ISO9660 synchronous, asynchronous, unaligned, preseek, directory-prefetch,
  and staged reads;
- dynarec and interpreter emulator runs without an SH-4 exception.

Physical-drive timing, tray behavior, CD-R variability, and cache aliases still
require hardware validation. None of those gates may be converted into a
support claim by emulator-only results.

## Transfer examples by destination

These are different transfer paths. A pointer accepted by one DMA engine is
not automatically a valid destination for another. CPU/G1 ownership, cache
maintenance, DMA address form, alignment and resource lifetime remain part of
each API's contract.

### Optical-drive (GD/G1) DMA

| Destination | Existing examples / coverage | Remaining teaching gap |
| --- | --- | --- |
| Main RAM | `cdrom/direct-read`, `cdrom/direct-async`, `cdrom/stream`; `cdrom/fiber-read` adds cooperative application-fiber waiting; `cdrom/fiber-disc-contract` covers cooperative streams with simulated transport | Fiber reads and cooperative streams need live-media and hardware validation |
| PVR RAM | `cdrom/fiber-vram`: host-verified texture, cooperative DMA wait and render fence without CPU texture readback; `cdrom/direct-raw-dma` includes simulated transfers/bounds | Physical-hardware execution remains required; ordinary one-shot reads support VRAM, staged streaming to VRAM is unsupported |
| AICA wave RAM | [Direct wave-RAM loads and streaming](../../examples/dreamcast/cdrom/direct-aica/README.md) covers owned loads, reservation fills and the optional `playback` target for direct PCM and ADPCM loops | The player guards each inactive half. IRQ and audio latency need hardware measurements |
| GAPS bridge SRAM | `cdrom/direct-gaps-stage`: explicit SRAM lease, GD-DMA completion, then G2 DMA to main RAM; `cdrom/fiber-disc-contract` checks the lease-based fiber adapter with a submission spy | A live-media fiber/GAPS example and bridge/hardware validation remain teaching gaps |

All example paths above are under `examples/dreamcast/`. The GAPS example is
serialized: it does not overlap GD/G1 and G2 access anywhere in bridge SRAM.
A missing or already-owned bridge is a SKIP, not a passing DMA test.

Ordinary synchronous and queued RAM/VRAM reads accept larger ranges and split
them into commands of at most 128 sectors. The lease-based GAPS APIs remain
single-command reads, limited to sixteen sectors and the lease's available byte
span. Raw 2352-byte DMA reads require even sector counts. See the
[DMA invariants](#direct-gd-rom-dma-invariants) for deadlines and retirement.

### Other engines, not additional GD-DMA destinations

| Path | Existing example | Purpose |
| --- | --- | --- |
| RAM/VRAM via SH-4 DMAC and PVR DMA | `basic/dma/speedtest` | Several memory directions/engines and a store-queue comparison; a benchmark rather than a lifetime tutorial |
| RAM to/from AICA RAM via G2 DMA | `basic/dma/g2-state` | Allocated sound-memory range, round-trip data and terminal channel state |
| Buffered TA registration via PVR DMA | `pvr/multipass_dma` | Per-pass double-buffered vertex staging and completion sequencing |

Staging disc data in main RAM for a later G2 upload remains a separate path
from the owned, loading-phase direct transfer above. Uploading prepared
texture bytes and registering TA vertices are different operations. Direct
disc-to-VRAM does not decompress, convert, or twiddle a texture automatically.

### Fiber integration

Include [`<kos/fiber_disc.h>`](../../include/kos/fiber_disc.h) on Dreamcast.
The adapter links from the kernel without an extra library. The disc worker
executes the I/O independently of the Service Executor. Attach the owner
thread and reserve one slot per live handle, including completed handles.
A stream with a transfer needs at least two slots. Use one waiter per handle.
`fiber_disc_read_dma` wraps ordinary RAM/VRAM reads, and
`fiber_disc_read_dma_gaps` targets a caller-owned lease. The owner main fiber
calls `fiber_disc_pump` and dispatches ready children with `fiber_switch`;
`fiber_disc_await` parks only the calling child. The pump wakes it after the
underlying request and callback have retired and request destruction succeeds.
When no child is ready the owner can use `fiber_disc_idle` to sleep briefly.
The pump retries retirement while a completion callback is still returning.
Inspect the copied terminal status before consuming data, then destroy the
read handle. Shutdown requests cancellation; continue pumping and dispatching
until retirement before destroying handles or the adapter.

Retain buffers and GAPS leases from submission through await completion,
including queue residence and cancellation. The driver pins a GAPS lease only
during execution; the adapter neither allocates nor releases it. Start a G2
consumer only after retirement and a successful read. Copy-engine claims do
not fence NIC activity; owner-authorized G1 remains allowed under NETWORK as
described in [GAPS ownership](transfer.md#gaps-bridge-ownership).

`fiber_disc_stream_start`, `fiber_disc_stream_await_ready` and
`fiber_disc_stream_transfer` provide cooperative staged reads into system RAM.
Check for READY before submitting a transfer, then await and retire each read.
After the last transfer or cancellation, `fiber_disc_stream_await` waits for
session retirement and all adapter transfer callbacks; read and stream handles
still need explicit destruction. G1 stays owned across the session, so do not
await unrelated queued disc work while holding it open. GAPS/VRAM streams, PIO,
PVR DMA and G2 DMA are not wrapped.

`fiber-read` uses main RAM; `fiber-vram` uses allocated texture RAM, renders
only after read retirement, and waits for render completion before freeing it.
[`fiber-disc-contract`](../../examples/dreamcast/cdrom/fiber-disc-contract/README.md)
checks RAM/GAPS adapter lifetimes and sibling scheduling with a submission spy;
its `stream-contract.c` uses simulated transport with real session/request
workers. These probes do not validate physical lease pinning or DMA.

Do not call blocking device waits from a child fiber and assume they suspend
only that fiber. A future adapter for another engine needs its own completion,
ownership, cancellation and quiescence contract. In particular, never free a
DMA destination merely because cancellation was requested or a callback began.

Software checks, emulator execution, and physical-hardware validation are
separate gates. Historical results in individual READMEs are not new runs of
all these examples, and no cross-target throughput claim is made here.
