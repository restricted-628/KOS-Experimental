# Networking and communications

[Manual](../README.md) · [Previous · Maple, VMU and system devices](devices.md) · [Next · AICA and sound](audio.md)

The integrated networking API uses [KOS network interfaces](../../include/kos/net.h) and the [socket interface](../../include/sys/socket.h). Selected [NetBSD 11 networking work](../../kernel/net/NETBSD-LICENSES) runs through the existing KOS sockets, timers and network worker. A functioning loader connection only establishes that the loader can communicate.

For two-console play with local and remote controllers, see [Multiplayer](../../addons/libMP/README.md#two-console-lan-play).

## Establish connectivity

1. Follow [basic networking](../../examples/dreamcast/network/basic) and select `KOS_INIT_FLAGS(INIT_DEFAULT | INIT_NET);` at file scope for automatic startup. Check which interface is active and how it acquired its address.
2. Test a numeric address with [IPv4 ping](../../examples/dreamcast/network/ping) or [IPv6 ping](../../examples/dreamcast/network/ping6). Test [name resolution](../../examples/dreamcast/network/dns-client) separately. If only names fail, inspect resolver configuration before changing the driver.
3. Use [UDP echo](../../examples/dreamcast/network/udpecho6) for datagram boundaries or [HTTP](../../examples/dreamcast/network/httpd) for a stream. For a stream, advance by the actual count returned from each send or receive. A zero-length receive on a stream with a nonempty request indicates end of input.
4. Stop accepting work, arrange for blocked workers to exit and join them before tearing down their sockets and interface. Preserve storage still owned by callbacks.

## Choose a link for the same sockets

BBA and LAN use Ethernet directly. For dial-up, SCIF serial or PPP over Ethernet, link
`-lppp` and include [ppp/ppp.h](../../addons/include/ppp/ppp.h). The same KOS socket,
UDP, TCP and resolver code runs above each interface. Applications select one default
interface at a time. Close sockets before changing links.

| Link | Startup with `KOS_INIT_FLAGS(INIT_DEFAULT)` |
| --- | --- |
| BBA or LAN with ordinary IP | Use automatic `INIT_NET` as above, or register the chosen adapter with `bba_init()` or `la_init()` and then call `net_init(0)`. |
| Dial-up modem | Call `ppp_init()`, then `ppp_modem_init(number, blind, &rate)`. Dialing can take up to 60 seconds after dial tone. |
| Serial peer | Call `ppp_init()`, then `ppp_scif_init(bps)`. Reserve SCIF for PPP. A serial loader cannot share the port. |
| PPPoE | Register an Ethernet adapter, call `net_init_no_dhcp()`, save the carrier interface and select it with `pppoe_init()` after `ppp_init()`. |

For example, to start a PPPoE session on a BBA from a game thread, include
`<dc/net/broadband_adapter.h>` and check every step. Keep the adapter registered
between connection attempts.

```c
int start_bba_pppoe(const char *user, const char *password) {
    if(bba_init() < 0 || net_init_no_dhcp() < 0)
        return -1;
    netif_t *carrier = net_default_dev;
    if(ppp_init() < 0)
        return -1;
    if(pppoe_init(carrier, NULL, 15000) < 0 ||
       ppp_set_login(user, password) < 0 ||
       ppp_connect_timed(30000) < 0) {
        ppp_shutdown();
        return -1;
    }
    return 0;
}
```

For all three PPP links, supply credentials with `ppp_set_login()` when required,
then call `ppp_connect_timed()`. It starts the socket core if necessary and sets
the default interface after every requested network protocol opens. A failed call requires cleanup with
`ppp_shutdown()` before a new attempt. Check shutdown for failure before reusing
the link. Calling `pppoe_cancel()` from a second thread requests cancellation.
Wait for the connecting thread to return before cleanup. Keep the carrier alive
until shutdown joins the PPP worker. A remote PADT closes that session and restores
the previous default. An ordinary local close attempts to send PADT.

Discovery and PPP negotiation have separate millisecond budgets. The example
requests the default service and allows 15 seconds for discovery and 30 seconds
for negotiation. For a named service, replace `NULL` with its name. An already
running stack keeps its configuration, so start without `INIT_NET` to avoid
an automatic DHCP request.

### Authentication and address families

The default client accepts PAP, CHAP-MD5 or a peer that requires no login.
PAP sends credentials in clear text. To require CHAP-MD5 and prevent fallback
to PAP, set the authentication flag before connecting. The client handles a
new challenge on an open link. CHAP does not encrypt the traffic or authenticate
the provider to the game.

IPv4 (IPCP) is the default. For IPv6 alone pass `PPP_NETWORK_IPV6`. For dual
stack, require both protocols as below. Insert this block after `ppp_init()`
and before `ppp_connect_timed()`. Supply a distinct, nonzero 64-bit local
interface identifier in host byte order for each endpoint.

```c
ppp_set_flags(ppp_get_flags() | PPP_FLAG_AUTH_CHAP);
if(ppp_set_networks(PPP_NETWORK_IPV4 | PPP_NETWORK_IPV6, interface_id) < 0) {
    ppp_shutdown();
    return -1;
}
```

Check `ppp_get_networks()` for the open protocols. A rejected required
protocol fails connection setup. IPv6CP negotiates identifiers and creates
the link-local address in `net_default_dev->ip6_lladdr`. The peer's link-local
address is in `ip6_gateway`. For a routed prefix, call
`net_icmp6_send_rsol(net_default_dev)` after connecting and wait with a game
deadline for `ip6_addr_count` to become nonzero. The peer must advertise an
autonomous /64 prefix. IPv6CP itself supplies neither a routed prefix nor DNS.

IPv6 requires a link MTU of at least 1280. PPPoE allows at most 1492 bytes,
leaving up to 1464 bytes for ordinary IPv4 UDP or 1444 bytes for IPv6 UDP.
Check `net_default_dev->mtu` and `mtu6` for smaller negotiated limits.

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
| BBA | Checks the link, transmit semaphore and descriptor without sleeping. Large frames can use one 2 KiB staging buffer and asynchronous G2 DMA. Short frames, IRQ sends and busy-channel fallback use PIO. Blocking sends retain the DMA path. |
| LAN adapter and W5500 | Each active adapter owns a transmit worker and four frame buffers of 1514 bytes each. Stop closes admission and joins the worker before hardware teardown. Queued frames can be discarded on stop. |
| Modem, SCIF PPP and PPPoE | The PPP thread drains up to four queued IP packets, one per receive and timer pass. Each entry keeps its IPv4 or IPv6 protocol number. Link phase changes discard queued data. |

The BBA has four transmit slots. A successful `bba_tx()` releases the caller’s buffer. The driver submits a staged frame only after DMA completion. Use `bba_get_tx_status()` to distinguish copying, submission, link changes, discards and pending descriptors. The driver checks completion in order, including when an interrupt was missed. It retries an aborted frame once and raises the FIFO threshold after underruns. With `BBA_TX_WAIT`, the wait for link and descriptor availability times out after five seconds with `BBA_TX_ERROR` and `ETIMEDOUT`. That limit excludes semaphore contention and the G2 copy itself. A timeout leaves outstanding buffers reserved for late completion.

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

## BBA shutdown

The BBA uses the [GAPS manager](transfer.md#gaps-bridge-ownership) for the
RX ring, wrap guard and TX slots. An interface stop preserves these resources
for restart. Final shutdown closes admission, checks DMA completion and retires
the controller before giving up ownership. A successful final shutdown on a
disc or known serial boot permits independent staging. For a [dcload-IP
launch](transfer.md#resident-dcload), finish console and file operations
before shutdown. Only the returning loader may reclaim the bridge. Never use
a failed shutdown as a signal to reuse the memory.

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
