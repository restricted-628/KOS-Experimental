# Networking and communications

[Manual](../README.md) · [Previous · Maple, VMU and system devices](devices.md) · [Next · AICA and sound](audio.md)

The integrated networking API uses [KOS network interfaces](../../include/kos/net.h) and the [socket interface](../../include/sys/socket.h). Selected [NetBSD 11 networking work](../../kernel/net/NETBSD-LICENSES) runs through the existing KOS sockets, timers and network worker. A functioning loader connection only establishes that the loader can communicate.

For two-console play with local and remote controllers, see [Multiplayer](../../addons/libMP/README.md#two-console-lan-play).

## Establish connectivity

1. Follow [basic networking](../../examples/dreamcast/network/basic) and select `KOS_INIT_FLAGS(INIT_DEFAULT | INIT_NET);` at file scope for automatic startup. Check which interface is active and how it acquired its address.
2. Test a numeric address with [IPv4 ping](../../examples/dreamcast/network/ping) or [IPv6 ping](../../examples/dreamcast/network/ping6). Test [name resolution](../../examples/dreamcast/network/dns-client) separately. If only names fail, inspect resolver configuration before changing the driver.
3. Use [UDP echo](../../examples/dreamcast/network/udpecho6) for datagram boundaries or [HTTP](../../examples/dreamcast/network/httpd) for a stream. For a stream, advance by the actual count returned from each send or receive. A zero-length receive on a stream with a nonempty request indicates end of input.
4. Stop accepting work, arrange for blocked workers to exit and join them before tearing down their sockets and interface. Preserve storage still owned by callbacks.

## Local sockets and packet limits

Normal networking also handles IPv4 loopback (127.0.0.1) and IPv6 loopback (::1). For an application that needs only local sockets, use `INIT_DEFAULT` and call `net_init_loopback()` before creating sockets. Check for a negative result. This skips device detection and DHCP, so use numeric addresses. Switching startup modes during a network lifetime fails with `EBUSY`. Shutdown closes admission for the remainder of that lifetime.

Loopback queues at most 32 waiting packets with a 128 KiB data budget. A full queue returns `ENOBUFS`. A successful UDP send means the stack accepted the packet. The receiver may still drop it. Each UDP or UDP-Lite socket accepts up to 256 records and defaults to 64 KiB of payload. Set `SO_RCVBUF` to a positive byte count up to 128 KiB. All receive queues share 256 KiB including record storage. A zero-byte datagram is a valid record.

ARP and IPv6 neighbor discovery retain one outgoing packet per unresolved neighbor within a shared 128 KiB budget. IPv4 and IPv6 can reassemble eight datagrams at once with up to 128 KiB of shared payload storage. When a limit is reached, new fragments can displace the oldest other incomplete datagram. IPv6 atomic fragments bypass the queue. The IPv6 input path walks Hop-by-Hop Options, Routing with zero segments left, Fragment and Destination Options. It validates header and option lengths before dispatch. A reassembled payload can carry Destination Options. Nested fragments and active source routes are rejected.

Use `shutdown(fd, SHUT_RD)` to wake blocked UDP readers. Join socket users and close all descriptors, including duplicates, before network shutdown. A successful loopback run establishes no physical adapter or loader handoff guarantees.

## Socket deadlines and errors

Set `SO_RCVTIMEO` and `SO_SNDTIMEO` at `SOL_SOCKET` with a `struct timeval`. Zero disables the application timeout. Positive fractions round up to a millisecond. A blocked receive, accept or TCP send returns `-1` with `EWOULDBLOCK` on expiry if no bytes are available. A partial transfer can return a positive count. UDP has no socket send queue to wait on. These deadlines do not cancel a packet already handed to the interface.

For a game loop, pass `MSG_DONTWAIT` to `sendto()` or set `O_NONBLOCK` on the UDP socket. On `EAGAIN` or `EWOULDBLOCK`, retry on a later tick. `ENOBUFS` indicates local buffer pressure. A hard interface failure returns `ENETDOWN`. A successful send means the stack accepted the datagram. It can still be waiting for address resolution or transmission.

Keep time-sensitive messages within one link frame. With a 1500-byte MTU, allow at most 1472 bytes of UDP payload for ordinary IPv4 or 1452 for IPv6 without extension headers. Use the negotiated MTU for PPP. Each fragment competes for transmit space separately. A busy interface can reject a later fragment after earlier fragments have left the machine.

| Interface | Nonblocking UDP output |
|---|---|
| BBA | Checks the link, transmit semaphore and descriptor without sleeping. Uses PIO so the caller never waits for completion of a G2 DMA copy. Blocking sends retain the DMA path. |
| LAN adapter and W5500 | Each active adapter owns a transmit worker and four frame buffers of 1514 bytes each. Stop closes admission and joins the worker before hardware teardown. Queued frames can be discarded on stop. |
| Modem and SCIF PPP | The PPP thread drains up to four queued IPv4 packets, one per receive and timer pass. Link phase changes discard queued data. Native IPv6 requires a separate negotiated protocol. |

The BBA has four transmit slots. A successful `bba_tx()` hands a frame to the controller. The driver checks completion in order, including when an interrupt was missed. It retries an aborted frame once and raises the FIFO threshold after underruns. With `BBA_TX_WAIT`, the wait for link and descriptor availability times out after five seconds with `BBA_TX_ERROR` and `ETIMEDOUT`. That limit excludes semaphore contention and the G2 copy itself. A timeout leaves outstanding buffers reserved for late completion.

After `connect()` returns `EINPROGRESS`, poll for `POLLOUT` and check `SO_ERROR` even when poll reports an error or hangup. Reading the integer clears the pending error. TCP limits connection setup to 30 seconds or a shorter positive send timeout. Close a failed socket and create a new one for the next attempt.

Use `shutdown(fd, SHUT_WR)` to send a FIN after queued bytes are acknowledged. Continue reading replies until EOF. TCP retries lost control packets and negotiates selective acknowledgments when the peer supports them. The receiver reports up to four ranges per ACK. The sender retains up to eight ranges and discards them on retransmission timeout. Enable `SO_KEEPALIVE` for long-lived connections. Probes start after two idle hours and repeat every 75 seconds. Eight unanswered probes cause a timeout.

Set TCP buffer sizes before connecting or on the listener for future accepts. A resize that would disturb queued data or shrink a live receive window fails with `EBUSY`. For listener replacement, enable `SO_REUSEADDR` before binding both listeners and close the old listener first. Existing accepted peers continue to use their original connection.

Matched ICMP and ICMPv6 errors can wake pollers. TCP reduces its segment size and resends outstanding bytes after valid packet-too-big feedback. Connected UDP and UDP-Lite sockets retain a lower path MTU for ten minutes. On `EMSGSIZE`, reduce the payload and retry. A pending datagram error can also be consumed by a send or an empty receive.

## UDP discovery and multicast

IPv4 broadcast sends require `SO_BROADCAST`. For multicast, bind the receive port and join the group on each receiving socket. To share the port, enable `SO_REUSEADDR` before each bind. Use the default interface. Close releases all of a socket's memberships.

| Family | Membership request and interface | Join and leave | Sender controls |
| --- | --- | --- | --- |
| IPv4 at `IPPROTO_IP` | `struct ip_mreq`, `INADDR_ANY` or the local IPv4 address | `IP_ADD_MEMBERSHIP`, `IP_DROP_MEMBERSHIP` | `IP_MULTICAST_TTL`, `IP_MULTICAST_LOOP` |
| IPv6 at `IPPROTO_IPV6` | `struct ipv6_mreq`, interface index zero | `IPV6_JOIN_GROUP`, `IPV6_LEAVE_GROUP` | `IPV6_MULTICAST_HOPS`, `IPV6_MULTICAST_LOOP` |

The default hop count is one and local delivery is enabled. A zero hop count limits delivery to local receivers. The stack allows eight memberships per socket and 32 total. Each broadcast or multicast datagram reaches at most 32 sockets subject to queue space. The network worker sends IGMPv2 and MLDv1 reports on the default device. Actual reception also depends on the adapter's multicast filter and the network. See the [dual-stack socket probe](../../tests/net-host-test/options.c) for complete call sequences.

## Adapter selection

| Device | Interface | Diagnostic boundary |
| --- | --- | --- |
| Broadband adapter | [BBA](../../kernel/arch/dreamcast/include/dc/net/broadband_adapter.h) | Keep [bridge SRAM](transfer.md) under its network owner. An independent staging request can legitimately fail. |
| LAN adapter | [LAN](../../kernel/arch/dreamcast/include/dc/net/lan_adapter.h) | Confirm device detection separately from IP configuration. |
| W5500 | [W5500](../../kernel/arch/dreamcast/include/dc/net/w5500_adapter.h) | Check the adapter-specific setup before testing sockets. |
| Modem | [Modem](../../kernel/arch/dreamcast/include/dc/modem), [PPP](../../addons/libppp) | Distinguish link establishment from address negotiation. |

LAN and modem probes share a reset register. A conflicting probe returns `EBUSY`. Run discovery in thread context. Modem reset requires at least 400 ms after release, and a probe resets the interface twice. Check `modem_set_mode()` for failure before starting PPP.

For manual handshaking, select `SCIF_FLOW_NONE` and use `scif_set_modem_lines()` with physical RTS and CTS levels. Leave peer-driven pins as inputs. `scif_get_modem_lines()` samples the wires. Serial loader and SPI ownership exclude these operations. With receive IRQs enabled, `scif_set_error_callback()` can signal a worker to read `scif_get_status()`. Keep the callback free of logging, waits and serial I/O.

For a missing log stream, check [SCIF](../../kernel/arch/dreamcast/include/dc/scif.h), [SCI](../../kernel/arch/dreamcast/include/dc/sci.h) and [debug I/O](../../include/kos/dbgio.h). The [SCIF example](../../examples/dreamcast/basic/scif-status) isolates serial state from socket activity. Keep loader transport and application-owned peripheral access coordinated.
