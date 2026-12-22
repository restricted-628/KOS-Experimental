# Network drivers and NetBSD stack adaptation

Task guide for KOS Experimental. Read root `AGENTS.md` first; this is a
routing aid, not permission for broad changes. Owning lane: **Networking/BBA**.

## Scope and entry points

KOS netif/driver lifecycle, BBA first, optional future adapters and the bounded NetBSD port.

- `kernel/net/net_core.c`
- `kernel/arch/dreamcast/hardware/network/broadband_adapter.c`
- `kernel/arch/dreamcast/hardware/network/lan_adapter.c`
- `kernel/arch/dreamcast/hardware/network/w5500_adapter.c`
- `kernel/arch/dreamcast/hardware/modem`
- `addons/libppp`
- `kernel/net/net_loop.c`, `net_udp.c`, `net_tcp_flow.h`, `net_ipv4_frag.c` and `NETBSD-LICENSES`
- `kernel/libc/koslib/poll.c` for socket readiness across descriptor aliases
- [Startup and memory budgets](../manual/network.md)

Relevant existing documentation (dated claims must be rechecked):

- `doc/history/background-execution-audit.md`
- `doc/manual/transfer.md`

## Preserve these boundaries

- D11 allows checked final BBA retirement after the software stop. Keep native loader I/O fenced after IP takeover, check the [restart contract](../manual/transfer.md#resident-dcload) and fail closed on unproven DMA, IRQ or bridge state. The pool/mbuf subset is not a compiled network protocol stack.
- Retain KOS scheduling/VFS/platform services. Translate socket constants, layouts, errors, options and readiness; never cast NetBSD ABI objects into KOS public objects.
- Bound memory; specify mbuf references, exhaustion, WAIT semantics, timer draining, RX context and close/dup/cancel. Do not use success-shaped no-op compatibility stubs.
- BBA first; LAN/PPP later; IPv6 is in scope. Router/workstation facilities are deferred. Platform configuration is not protocol code and networking must not require the Service Executor.

## Coordinate before changing

- VFS descriptors
- GAPS/loader, IRQ/G2 and storage
- Fibers for optional nonblocking waits
- Flash settings

## Validation entry points

After building the assigned checkout, compile the local SH-4 socket probes from its root.

```sh
kos-cc -Wall -Wextra -Werror -Ikernel/net tests/net-host-test/target.c -o /tmp/net-host.elf
kos-cc -Wall -Wextra -Werror -Ikernel/net tests/net-host-test/options.c -o /tmp/net-options.elf
kos-cc -Wall -Wextra -Werror -Ikernel/net tests/net-host-test/packets.c -o /tmp/net-packets.elf
```

For PPP changes, rebuild libppp and link `tests/net-host-test/pppoe.c` and `tests/net-host-test/ppp-serial.c` separately with `kos-cc -Wall -Wextra -Werror` and `-lppp`. Run without an adapter and check for `RESULT: PASS`. These use simulated peers.

Run each ELF without an adapter. Check for `PASS host stack` on the first and `PASS net features` on the other two. The first covers checksums, UDP, UDP-Lite, poll, descriptor reuse, shutdown and TCP over both families. The second covers options, errors, backpressure, listener replacement, half-close and local groups. The third feeds IPv6 extension chains and quoted path MTU feedback into the stack. Use a separate peer or a simulated interface to check on-wire loss recovery and membership reports.

Host test directories with inspected Makefile targets:

- `tests/net-retirement-test` — actual-body host retirement/caller tests plus
  separate SH ELF linkage, scheduler and custom-pointer probes; see its README.
  Host shims and emulator execution do not prove physical NIC retirement.

Choose an appropriate target probe for the assigned change; do not invent one as already passing.

These are entry points, not a request to run all tests or a claim of success.
Build only in an assigned isolated checkout. Record the exact compiler/flags,
revision and result. Separate host, target-link, emulator and hardware evidence.

## Known gate and task handoff

Private audit locations come from the external control folder. Do not copy vendor code or publish research/local paths.

Before editing, state the bounded bug/feature, file scope, owning checkout,
related decision IDs in `notes.md`, and interface partners. On completion or
interruption, update the assigned private handoff with evidence, remaining dirty
work and one next action. Propose central decision/changelog updates to
integration; do not silently rewrite another subsystem's contract.
