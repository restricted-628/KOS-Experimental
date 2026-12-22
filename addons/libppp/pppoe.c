/* KallistiOS ##version##
   PPP over Ethernet client (RFC 2516)
   Copyright (C) 2026 Joseph Black
*/
#include <errno.h>
#include <string.h>
#include <kos/irq.h>
#include <kos/timer.h>
#include "ppp_internal.h"

enum { DISCOVERY = 0x8863, SESSION = 0x8864, HEADER = 20, QUEUE_SIZE = 4,
       PADI = 0x09, PADO = 0x07, PADR = 0x19, PADS = 0x65, PADT = 0xa7,
       SERVICE = 0x101, AC_NAME = 0x102, HOST_UNIQ = 0x103, COOKIE = 0x104,
       RELAY = 0x110 };

typedef struct {
    uint16_t size;
    uint8_t bytes[1508];
} poe_packet_t;

/* One libppp link. Only the input hook produces queue entries. All protocol
   work and Ethernet output run in thread context with libppp serialization. */
static struct {
    netif_t *eth;
    uint32_t timeout, token;
    uint8_t peer[6], service[255], service_len;
    uint16_t session;
    bool active, cancelled, terminated;
    unsigned head, count;
    poe_packet_t queue[QUEUE_SIZE];
    _Alignas(32) uint8_t tx[1514];
    _Alignas(32) uint8_t rx[1508];
} poe;

static unsigned get16(const uint8_t *p) {
    return (p[0] << 8) | p[1];
}

static void put16(uint8_t *p, unsigned value) {
    p[0] = value >> 8;
    p[1] = value;
}

/* The kernel references this symbol weakly. Unrelated games pull in no PPP
   driver or buffers. Ethernet padding is outside the advertised length. */
int pppoe_input(netif_t *eth, const uint8_t *frame, int len) {
    if(len < HEADER || frame[14] != 0x11 || (frame[6] & 1))
        return 0;
    unsigned type = get16(frame + 12), code = frame[15];
    unsigned sid = get16(frame + 16), size = get16(frame + 18);
    if(size > 1494 || size > (unsigned)len - HEADER)
        return 0;

    irq_disable_scoped();
    if(!poe.active || poe.eth != eth || poe.cancelled || poe.terminated ||
       memcmp(frame, eth->mac_addr, 6) || !memcmp(frame + 6, eth->mac_addr, 6))
        return 0;
    if(poe.session) {
        if(sid != poe.session || memcmp(frame + 6, poe.peer, 6))
            return 0;
        if(type == DISCOVERY && code == PADT) {
            poe.terminated = true;
            return 0;
        }
        if(type != SESSION || code || size < 2 || (frame[20] & 1) ||
           !(frame[21] & 1))
            return 0;
    }
    else if(type != DISCOVERY || (code != PADO && code != PADS))
        return 0;

    if(poe.count == QUEUE_SIZE)
        return 0;
    poe_packet_t *pkt = &poe.queue[(poe.head + poe.count++) % QUEUE_SIZE];
    pkt->size = size + (poe.session ? 0 : 14);
    memcpy(pkt->bytes, frame + (poe.session ? HEADER : 6), pkt->size);
    return 0;
}

/* Discovery retains source address, code and session ID alongside tags. */
static int receive(void) {
    irq_disable_scoped();
    if(poe.cancelled || poe.terminated || !(poe.eth->flags & NETIF_RUNNING)) {
        errno = poe.cancelled ? ECANCELED : ENETDOWN;
        return -1;
    }
    if(!poe.count)
        return 0;

    poe_packet_t *pkt = &poe.queue[poe.head];
    memcpy(poe.rx, pkt->bytes, pkt->size);
    poe.head = (poe.head + 1) % QUEUE_SIZE;
    --poe.count;
    return pkt->size;
}

static int transmit(unsigned code, unsigned size) {
    netif_t *eth = poe.eth;
    if(!(eth->flags & NETIF_RUNNING) || poe.terminated ||
       (poe.cancelled && code != PADT)) {
        errno = ENETDOWN;
        return -1;
    }
    if(code == PADI)
        memset(poe.tx, 0xff, 6);
    else
        memcpy(poe.tx, poe.peer, 6);
    memcpy(poe.tx + 6, eth->mac_addr, 6);
    put16(poe.tx + 12, code ? DISCOVERY : SESSION);
    poe.tx[14] = 0x11;
    poe.tx[15] = code;
    put16(poe.tx + 16, poe.session);
    put16(poe.tx + 18, size);
    int rc = eth->if_tx(eth, poe.tx, HEADER + size, NETIF_NOBLOCK);
    if(rc == NETIF_TX_OK)
        return 0;
    errno = rc == NETIF_TX_AGAIN ? EAGAIN : ENETDOWN;
    return -1;
}

/* Cover back-to-back control packets and a previous Ethernet DMA. */
static int transmit_retry(unsigned code, unsigned size) {
    for(int i = 0; ; ++i) {
        if(!transmit(code, size))
            return 0;
        if(errno != EAGAIN || irq_inside_int() || i == 49)
            return -1;
        thd_sleep(1);
    }
}

static bool append(unsigned *used, unsigned tag, const void *data, size_t n) {
    if(*used + 4 + n > 1494)
        return false;
    uint8_t *p = poe.tx + HEADER + *used;
    put16(p, tag);
    put16(p + 2, n);
    memcpy(p + 4, data, n);
    *used += 4 + n;
    return true;
}

/* Validate the complete offer before replacing the retransmit image. */
static int accept_offer(unsigned size, unsigned *used, bool offered) {
    const uint8_t *p = poe.rx;
    unsigned sid = get16(p + 10);
    if(p[9] != (offered ? PADS : PADO) ||
       (offered ? memcmp(p, poe.peer, 6) != 0 : sid != 0))
        return 0;
    const uint8_t *cookie = NULL, *relay = NULL;
    bool host = false, service = false, ac = false, error = false;
    for(unsigned off = 14; off < size;) {
        if(size - off < 4)
            return 0;
        unsigned tag = get16(p + off), n = get16(p + off + 2);
        off += 4;
        if(n > size - off)
            return 0;
        if(!tag) {
            if(n)
                return 0;
            break;
        }
        if(tag == HOST_UNIQ) {
            if(host || n != 4 || memcmp(p + off, &poe.token, 4))
                return 0;
            host = true;
        }
        else if(tag == SERVICE && n == poe.service_len && !memcmp(p + off, poe.service, n))
            service = true;
        else if(tag == AC_NAME)
            ac = true;
        else if(tag == COOKIE)
            cookie = p + off - 2;
        else if(tag == RELAY)
            relay = p + off - 2;
        else if(tag >= 0x201 && tag <= 0x203)
            error = true;
        off += n;
    }
    if(!host)
        return 0;
    if(offered && error) {
        errno = ECONNREFUSED;
        return -1;
    }
    if(!service || error)
        return 0;
    if(offered) {
        if(!sid || sid == 0xffff)
            return 0;
        irq_disable_scoped();
        poe.count = 0;
        poe.session = sid;
        return 1;
    }
    if(!ac)
        return 0;
    unsigned n = *used;
    if((cookie && !append(&n, COOKIE, cookie + 2, get16(cookie))) ||
       (relay && !append(&n, RELAY, relay + 2, get16(relay))))
        return 0;
    memcpy(poe.peer, p, 6);
    *used = n;
    return 1;
}

static int detect(ppp_device_t *dev) {
    (void)dev;
    if(!poe.eth || !(poe.eth->flags & NETIF_RUNNING)) {
        errno = ENETDOWN;
        return -1;
    }
    return 0;
}

static int disconnect(ppp_device_t *dev) {
    (void)dev;
    {
        irq_disable_scoped();
        poe.active = false;
        poe.count = 0;
    }
    if(poe.session && !poe.terminated)
        transmit_retry(PADT, 0);
    poe.session = 0;
    return 0;
}

static int discover(ppp_device_t *dev) {
    unsigned used = 0, code = PADI, backoff = 1000;
    uint64_t deadline = timer_ms_gettime64() + poe.timeout, retry = 0;
    ++poe.token;
    append(&used, SERVICE, poe.service, poe.service_len);
    append(&used, HOST_UNIQ, &poe.token, 4);
    {
        irq_disable_scoped();
        poe.head = poe.count = 0;
        poe.cancelled = poe.terminated = false;
        poe.active = true;
    }
    for(;;) {
        uint64_t now = timer_ms_gettime64();
        if(now >= deadline) {
            errno = ETIMEDOUT;
            break;
        }
        int n = receive();
        if(n < 0)
            break;
        if(n) {
            int result = accept_offer(n, &used, code == PADR);
            if(result < 0)
                break;
            if(result) {
                if(code == PADR)
                    return 0;
                code = PADR;
                retry = 0;
                backoff = 1000;
            }
        }
        if(now >= retry) {
            if(transmit(code, used) < 0) {
                if(errno != EAGAIN)
                    break;
                retry = now + 5;
            }
            else {
                retry = now + backoff;
                if(backoff < 8000)
                    backoff *= 2;
            }
        }
        thd_sleep(1);
    }
    disconnect(dev);
    return -1;
}

static const uint8_t *read_frame(ppp_device_t *dev, ssize_t *len) {
    (void)dev;
    *len = receive();
    return *len > 0 ? poe.rx : NULL;
}

static int write_frame(ppp_device_t *dev, const uint8_t *data, size_t len,
                       uint32_t protocol) {
    (void)dev;
    if(len > 1492 || !poe.session) {
        errno = len > 1492 ? EMSGSIZE : ENETDOWN;
        return -1;
    }
    put16(poe.tx + HEADER, protocol);
    if(len)
        memcpy(poe.tx + HEADER + 2, data, len);
    return transmit_retry(0, len + 2);
}

static ppp_device_t device = {
    .name = "pppoe", .descr = "PPP over Ethernet", .flags = PPP_DEVICE_PACKET,
    .detect = detect, .init = discover, .shutdown = disconnect,
    .tx = write_frame, .rx = read_frame
};

int pppoe_init(netif_t *eth, const char *service, uint32_t timeout_ms) {
    size_t n = service ? strnlen(service, 256) : 0;
    if(!eth || !eth->if_tx || (eth->flags & NETIF_NOETH) || eth->mtu < 1500 ||
       !timeout_ms || n > 255) {
        errno = EINVAL;
        return -1;
    }
    if(ppp_set_device(&device) < 0)
        return -1;
    poe.eth = eth;
    poe.timeout = timeout_ms;
    poe.service_len = n;
    if(n)
        memcpy(poe.service, service, n);
    return 0;
}

void pppoe_cancel(void) {
    irq_disable_scoped();
    if(poe.active)
        poe.cancelled = true;
}
