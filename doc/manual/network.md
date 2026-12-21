# Networking and communications

[Manual](../README.md) · [Previous · Maple, VMU and system devices](devices.md) · [Next · AICA and sound](audio.md)

The integrated networking API uses [KOS network interfaces](../../include/kos/net.h) and the [socket interface](../../include/sys/socket.h). Selected [NetBSD 11 networking work](../../kernel/net/NETBSD-LICENSES) runs through the existing KOS sockets, timers and network worker. A functioning loader connection only establishes that the loader can communicate.

## Establish connectivity

1. Follow [basic networking](../../examples/dreamcast/network/basic) and select `KOS_INIT_FLAGS(INIT_DEFAULT | INIT_NET);` at file scope for automatic startup. Check which interface is active and how it acquired its address.
2. Test a numeric address with [IPv4 ping](../../examples/dreamcast/network/ping) or [IPv6 ping](../../examples/dreamcast/network/ping6). Test [name resolution](../../examples/dreamcast/network/dns-client) separately. If only names fail, inspect resolver configuration before changing the driver.
3. Use [UDP echo](../../examples/dreamcast/network/udpecho6) for datagram boundaries or [HTTP](../../examples/dreamcast/network/httpd) for a stream. For a stream, advance by the actual count returned from each send or receive. A zero-length receive on a stream with a nonempty request indicates end of input.
4. Stop accepting work, arrange for blocked workers to exit and join them before tearing down their sockets and interface. Preserve storage still owned by callbacks.

## Local sockets and packet limits

Normal networking also handles IPv4 loopback (127.0.0.1) and IPv6 loopback (::1). For an application that needs only local sockets, use `INIT_DEFAULT` and call `net_init_loopback()` before creating sockets. Check for a negative result. This skips device detection and DHCP, so use numeric addresses. Switching startup modes during a network lifetime fails with `EBUSY`. Shutdown closes admission for the remainder of that lifetime.

Loopback queues at most 32 waiting packets with a 128 KiB data budget. A full queue returns `ENOBUFS`. A successful UDP send means the stack accepted the packet. The receiver may still drop it. Each UDP or UDP-Lite socket accepts up to 256 records and defaults to 64 KiB of payload. Set `SO_RCVBUF` to a positive byte count up to 128 KiB. All receive queues share 256 KiB including record storage. A zero-byte datagram is a valid record.

ARP and IPv6 neighbor discovery retain one outgoing packet per unresolved neighbor within a shared 128 KiB budget. IPv4 and IPv6 can reassemble eight datagrams at once with up to 128 KiB of shared payload storage. When a limit is reached, new fragments can displace the oldest other incomplete datagram. IPv6 atomic fragments bypass the queue. IPv6 supports a Fragment header immediately after the base header. General extension header chains are outside this implementation.

Use `shutdown(fd, SHUT_RD)` to wake blocked UDP readers. Join socket users and close all descriptors, including duplicates, before network shutdown. A successful loopback run establishes no physical adapter or loader handoff guarantees.

## Adapter selection

| Device | Interface | Diagnostic boundary |
| --- | --- | --- |
| Broadband adapter | [BBA](../../kernel/arch/dreamcast/include/dc/net/broadband_adapter.h) | Keep [bridge SRAM](transfer.md) under its network owner. An independent staging request can legitimately fail. |
| LAN adapter | [LAN](../../kernel/arch/dreamcast/include/dc/net/lan_adapter.h) | Confirm device detection separately from IP configuration. |
| W5500 | [W5500](../../kernel/arch/dreamcast/include/dc/net/w5500_adapter.h) | Check the adapter-specific setup before testing sockets. |
| Modem | [Modem](../../kernel/arch/dreamcast/include/dc/modem), [PPP](../../addons/libppp) | Distinguish link establishment from address negotiation. |

For a missing log stream, check [SCIF](../../kernel/arch/dreamcast/include/dc/scif.h), [SCI](../../kernel/arch/dreamcast/include/dc/sci.h) and [debug I/O](../../include/kos/dbgio.h). The [SCIF example](../../examples/dreamcast/basic/scif-status) isolates serial state from socket activity. Keep loader transport and application-owned peripheral access coordinated.
