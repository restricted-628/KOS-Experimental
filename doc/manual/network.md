# Networking and communications

[Manual](../README.md) · [Previous · Maple, VMU and system devices](devices.md) · [Next · AICA and sound](audio.md)

The integrated networking API uses [KOS network interfaces](../../include/kos/net.h) and the [socket interface](../../include/sys/socket.h). External stack experiments do not change the application ABI. A functioning loader connection only establishes that the loader can communicate.

## Establish connectivity

1. Follow [basic networking](../../examples/dreamcast/network/basic) and select `KOS_INIT_FLAGS(INIT_DEFAULT | INIT_NET);` at file scope for automatic startup. Check which interface is active and how it acquired its address.
2. Test a numeric address with [IPv4 ping](../../examples/dreamcast/network/ping) or [IPv6 ping](../../examples/dreamcast/network/ping6). Test [name resolution](../../examples/dreamcast/network/dns-client) separately. If only names fail, inspect resolver configuration before changing the driver.
3. Use [UDP echo](../../examples/dreamcast/network/udpecho6) for datagram boundaries or [HTTP](../../examples/dreamcast/network/httpd) for a stream. For a stream, advance by the actual count returned from each send or receive. A zero-length receive on a stream with a nonempty request indicates end of input.
4. Stop accepting work, arrange for blocked workers to exit and join them before tearing down their sockets and interface. Preserve storage still owned by callbacks.

## Adapter selection

| Device | Interface | Diagnostic boundary |
| --- | --- | --- |
| Broadband adapter | [BBA](../../kernel/arch/dreamcast/include/dc/net/broadband_adapter.h) | Keep [bridge SRAM](transfer.md) under its network owner. An independent staging request can legitimately fail. |
| LAN adapter | [LAN](../../kernel/arch/dreamcast/include/dc/net/lan_adapter.h) | Confirm device detection separately from IP configuration. |
| W5500 | [W5500](../../kernel/arch/dreamcast/include/dc/net/w5500_adapter.h) | Check the adapter-specific setup before testing sockets. |
| Modem | [Modem](../../kernel/arch/dreamcast/include/dc/modem), [PPP](../../addons/libppp) | Distinguish link establishment from address negotiation. |

For a missing log stream, check [SCIF](../../kernel/arch/dreamcast/include/dc/scif.h), [SCI](../../kernel/arch/dreamcast/include/dc/sci.h) and [debug I/O](../../include/kos/dbgio.h). The [SCIF example](../../examples/dreamcast/basic/scif-status) isolates serial state from socket activity. Keep loader transport and application-owned peripheral access coordinated.
