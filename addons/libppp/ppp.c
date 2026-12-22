/* KallistiOS ##version##

   libppp/ppp.c
   Copyright (C) 2007, 2014 Lawrence Sebald
*/

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>
#include <errno.h>

#include <kos/mutex.h>
#include <kos/sem.h>

#include <arch/timer.h>

#include <ppp/ppp.h>

#include "ppp_internal.h"
#include "fcs.h"

#define FLAG_SEQUENCE 0x7e
#define ADDRESS_FIELD 0xff
#define CONTROL_FIELD 0x03

#define ESCAPE_CHAR   0x7d

/* What do we expect next? */
#define EXPECT_FLAGSEQ 1
#define EXPECT_ADDRESS 2
#define EXPECT_CONTROL 3
#define EXPECT_DATA    4

static ppp_state_t ppp_state;
static mutex_t mutex = RECURSIVE_MUTEX_INITIALIZER;
static semaphore_t established_sem = SEM_INITIALIZER(0);
static kthread_t *waiting_thd = NULL;
static int conn_rv = 0;
static bool joining, connecting;
static uint64_t negotiation_deadline;
static netif_t *previous_if;

/* Receive buffer. This should never be touched by anything but the PPP thread.
   1504 bytes = 1500 byte MRU + 2 bytes for protocol + 2 bytes for FCS. */
#define PPP_MRU 1500
static uint8_t ppp_recvbuf[PPP_MRU + 4];
static size_t ppp_recvbuf_len;

/* Nonblocking IP output belongs to the PPP thread. It shares the existing
   recursive protocol mutex and drains one frame per receive/timer pass. */
enum { PPP_TX_SLOTS = 4 };
static struct {
    uint16_t len, protocol;
    uint8_t data[PPP_MRU];
} pending[PPP_TX_SLOTS];
static unsigned tx_head, tx_count;

TAILQ_HEAD(ppp_proto_list, ppp_proto);
static struct ppp_proto_list protocols = TAILQ_HEAD_INITIALIZER(protocols);

/* Forward declaration. */
static netif_t ppp_if;

#ifdef PPP_DEBUG
const char *phases[5] = {
    "Dead", "Establish", "Authenticate", "Network", "Terminate"
};
#endif

static inline void set_accm_bit(uint32_t *accm, uint8_t bit) {
    int pos1 = bit >> 5;
    int pos2 = bit & 0x1F;

    accm[pos1] |= (1u << pos2);
}

static inline int check_accm_bit(uint32_t *accm, uint8_t bit) {
    int pos1 = bit >> 5;
    int pos2 = bit & 0x1F;

    return accm[pos1] & (1u << pos2);
}

static bool network_open(uint16_t protocol) {
    uint32_t family = protocol == PPP_PROTOCOL_IPv6 ? PPP_NETWORK_IPV6 : PPP_NETWORK_IPV4;
    return ppp_state.phase == PPP_PHASE_NETWORK && (ppp_state.opened & family);
}

int ppp_send(const uint8_t *data, size_t len, uint16_t proto) {
    uint8_t tmp[5];
    uint16_t fcs = INITIAL_FCS;
    size_t i, j, run_len = 0;
    const uint8_t *run_start = data;

    /* We can't use mutex_lock() inside an IRQ, so we have this song and dance
       with mutex_trylock() instead in that case. */
    if(irq_inside_int()) {
        if(mutex_trylock(&mutex)) {
            errno = EAGAIN;
            return -1;
        }
    }
    else {
        mutex_lock(&mutex);
    }

    if(!ppp_state.device) {
        mutex_unlock(&mutex);
        errno = ENETDOWN;
        return -1;
    }

    if(ppp_state.phase == PPP_PHASE_DEAD ||
       ((proto == PPP_PROTOCOL_IPv4 || proto == PPP_PROTOCOL_IPv6) && !network_open(proto))) {
        mutex_unlock(&mutex);
        errno = ENETDOWN;
        return -1;
    }

    if(ppp_state.device->flags & PPP_DEVICE_PACKET) {
        int rc = ppp_state.device->tx(ppp_state.device, data, len, proto);
        mutex_unlock(&mutex);
        return rc;
    }

    /* Send the start of the framing out first. */
    i = 0;
    tmp[i++] = FLAG_SEQUENCE;

    if(check_accm_bit(ppp_state.out_accm, ADDRESS_FIELD)) {
        tmp[i++] = ESCAPE_CHAR;
        tmp[i++] = ADDRESS_FIELD ^ 0x20;
    }
    else {
        tmp[i++] = ADDRESS_FIELD;
    }

    if(check_accm_bit(ppp_state.out_accm, CONTROL_FIELD)) {
        tmp[i++] = ESCAPE_CHAR;
        tmp[i++] = CONTROL_FIELD ^ 0x20;
    }
    else {
        tmp[i++] = CONTROL_FIELD;
    }

    fcs = (fcs >> 8) ^ fcstab[(fcs ^ ADDRESS_FIELD) & 0xFF];
    fcs = (fcs >> 8) ^ fcstab[(fcs ^ CONTROL_FIELD) & 0xFF];

    if(ppp_state.device->tx(ppp_state.device, tmp, i, 0) < 0)
        goto failed;

    /* Next deal with the PPP protocol field. */
    i = 0;

    if(check_accm_bit(ppp_state.out_accm, (uint8_t)(proto >> 8))) {
        tmp[i++] = ESCAPE_CHAR;
        tmp[i++] = ((uint8_t)(proto >> 8)) ^ 0x20;
    }
    else {
        tmp[i++] = (uint8_t)(proto >> 8);
    }

    if(check_accm_bit(ppp_state.out_accm, (uint8_t)proto)) {
        tmp[i++] = ESCAPE_CHAR;
        tmp[i++] = ((uint8_t)proto) ^ 0x20;
    }
    else {
        tmp[i++] = (uint8_t)proto;
    }

    fcs = (fcs >> 8) ^ fcstab[(fcs ^ ((uint8_t)(proto >> 8))) & 0xFF];
    fcs = (fcs >> 8) ^ fcstab[(fcs ^ ((uint8_t)proto)) & 0xFF];

    if(ppp_state.device->tx(ppp_state.device, tmp, i, 0) < 0)
        goto failed;

    /* Deal with the data now. */
    for(j = 0; j < len; ++j) {
        if(check_accm_bit(ppp_state.out_accm, data[j])) {
            /* Send everything up to this point. */
            if(run_len && ppp_state.device->tx(ppp_state.device, run_start, run_len, 0) < 0)
                goto failed;

            /* Escape the current byte and send it. */
            tmp[0] = ESCAPE_CHAR;
            tmp[1] = data[j] ^ 0x20;
            if(ppp_state.device->tx(ppp_state.device, tmp, 2, 0) < 0)
                goto failed;

            /* Restart the run counter. */
            run_start = data + j + 1;
            run_len = 0;
        }
        else {
            ++run_len;
        }

        fcs = (fcs >> 8) ^ fcstab[(fcs ^ data[j]) & 0xFF];
    }

    /* Send anything left over. */
    if(run_len && ppp_state.device->tx(ppp_state.device, run_start, run_len, 0) < 0)
        goto failed;

    /* Finish up with the FCS and tack it onto the end along with an extra flag
       sequence to mark the end of the packet. */
    fcs = fcs ^ 0xFFFF;
    i = 0;

    if(check_accm_bit(ppp_state.out_accm, (uint8_t)(fcs & 0xFF))) {
        tmp[i++] = ESCAPE_CHAR;
        tmp[i++] = ((uint8_t)(fcs & 0xFF)) ^ 0x20;
    }
    else {
        tmp[i++] = (uint8_t)(fcs & 0xFF);
    }

    if(check_accm_bit(ppp_state.out_accm, (uint8_t)((fcs >> 8) & 0xFF))) {
        tmp[i++] = ESCAPE_CHAR;
        tmp[i++] = ((uint8_t)((fcs >> 8) & 0xFF)) ^ 0x20;
    }
    else {
        tmp[i++] = (uint8_t)((fcs >> 8) & 0xFF);
    }

    tmp[i++] = FLAG_SEQUENCE;

    if(ppp_state.device->tx(ppp_state.device, tmp, i, PPP_TX_END_OF_PKT) < 0)
        goto failed;

    /* Clean up, we're done. */
    mutex_unlock(&mutex);

    return 0;

failed:
    mutex_unlock(&mutex);
    return -1;
}

static int ppp_input(const uint8_t *frame, size_t bytes) {
    ppp_protocol_t *i;
    if(!bytes)
        return -1;
    size_t prefix = (frame[0] & 1) ? 1 : 2;
    if(bytes < prefix)
        return -1;
    uint16_t proto = prefix == 1 ? frame[0] : (frame[0] << 8) | frame[1];
    const uint8_t *ptr = frame + prefix;
    size_t len = bytes - prefix;

    /* Control packets can carry link padding beyond their own length. */
    if(len > PPP_MRU)
        return -1;
    if(((proto == PPP_PROTOCOL_IPV6CP || proto == PPP_PROTOCOL_IPv6) &&
        !(ppp_state.networks & PPP_NETWORK_IPV6)) ||
       ((proto == PPP_PROTOCOL_IPCP || proto == PPP_PROTOCOL_IPv4) &&
        !(ppp_state.networks & PPP_NETWORK_IPV4)))
        return ppp_lcp_send_proto_reject(proto, ptr, len);
    if(proto == PPP_PROTOCOL_LCP || proto == PPP_PROTOCOL_IPCP ||
       proto == PPP_PROTOCOL_IPV6CP || proto == PPP_PROTOCOL_PAP ||
       proto == PPP_PROTOCOL_CHAP) {
        if(len < 4)
            return -1;
        size_t declared = (ptr[2] << 8) | ptr[3];
        if(declared < 4 || declared > len)
            return -1;
        len = declared;
    }

    /* Look for the specified protocol in the list of registered protocols. */
    TAILQ_FOREACH(i, &protocols, entry) {
        if(i->code == proto)
            return i->input(i, ptr, len);
    }

    /* We didn't find it in the protocols list, so send a protocol reject. */
    return ppp_lcp_send_proto_reject(proto, ptr, len);
}

/* PPP thread function. */
void *ppp_main(void *arg) {
    const uint8_t *data, *cur;
    uint8_t ch;
    ssize_t data_len;
    int esc = 0, expect = EXPECT_FLAGSEQ;
    uint16_t fcs = INITIAL_FCS;
    ppp_protocol_t *i;
    uint64_t now;

    (void)arg;

    /* Begin establishing a connection. */
    _ppp_enter_phase(PPP_PHASE_ESTABLISH);

    /* Loop as long as the link is open. */
    for(;;) {
        mutex_lock(&mutex);

        if(!ppp_state.initted || ppp_state.phase == PPP_PHASE_DEAD) {
            mutex_unlock(&mutex);
            break;
        }
        if(tx_count && ppp_state.phase == PPP_PHASE_NETWORK) {
            /* A family can close between queue admission and transmission. */
            int rc = 0;
            if(network_open(pending[tx_head].protocol))
                rc = ppp_send(pending[tx_head].data, pending[tx_head].len,
                              pending[tx_head].protocol);
            if(!rc) {
                tx_head = (tx_head + 1) % PPP_TX_SLOTS;
                --tx_count;
            }
            else if(!(ppp_state.device->flags & PPP_DEVICE_PACKET) || errno != EAGAIN) {
                _ppp_enter_phase(PPP_PHASE_DEAD);
                mutex_unlock(&mutex);
                break;
            }
        }

        data_len = 0;
        if(!(cur = data = ppp_state.device->rx(ppp_state.device, &data_len))) {
            if(data_len < 0) {
                int error = errno;
                _ppp_enter_phase(PPP_PHASE_DEAD);
                if(error == ECANCELED)
                    conn_rv = -ECANCELED;
                mutex_unlock(&mutex);
                break;
            }
            goto check_timeouts;
        }
        if(ppp_state.device->flags & PPP_DEVICE_PACKET) {
            if(data_len > 0 && data_len <= 1494)
                ppp_input(data, (size_t)data_len);
            goto check_timeouts;
        }

        while(data_len > 0 && ppp_state.phase != PPP_PHASE_DEAD) {
            --data_len;
            ch = *cur++;

            /* Go through some special edge cases... */
            if(ch == FLAG_SEQUENCE) {
                if(esc) {
                    /* A flag after an escape aborts the incomplete frame. */
                    esc = 0;
                    expect = EXPECT_ADDRESS;
                    fcs = INITIAL_FCS;
                    ppp_recvbuf_len = 0;
                    continue;
                }
                /* A flag sequence marks the beginning of a packet. Check what
                   we should do with whatever we have already. */
                switch(expect) {
                    case EXPECT_FLAGSEQ:
                        expect = EXPECT_ADDRESS;
                        break;

                    case EXPECT_ADDRESS:
                        /* Empty packet (or time fill). No matter, just continue
                           expecting the all points address next. */
                        break;

                    case EXPECT_CONTROL:
                        DBG("ppp: aborting packet, unexpected flag sequence\n");

                        expect = EXPECT_ADDRESS;
                        ppp_recvbuf_len = 0;
                        fcs = INITIAL_FCS;
                        break;

                    case EXPECT_DATA:
                        /* Check the FCS so far, and see if the packet is valid.
                           If it is, then pass the packet along to the proper
                           protocol handler. */
                        if(fcs == FINAL_FCS && ppp_recvbuf_len >= 3) {
                            /* This is a good packet, pass it along. */
                            ppp_input(ppp_recvbuf, ppp_recvbuf_len - 2);
                        }
                        else    {
                            DBG("ppp: dropping packet with bad final fcs, got: "
                                "%04x\n", fcs);
                            DBG("ppp: was for proto %02x%02x\n", ppp_recvbuf[0],
                                ppp_recvbuf[1]);
                            DBG("ppp: was %d bytes long\n",
                                (int)ppp_recvbuf_len);
                        }

                        expect = EXPECT_ADDRESS;
                        fcs = INITIAL_FCS;
                        ppp_recvbuf_len = 0;
                        break;
                }
            }
            else if(ch == ESCAPE_CHAR) {
                esc = 1;
            }
            else if(check_accm_bit(ppp_state.in_accm, ch)) {
                DBG("ppp: dropping character that should be escaped: %02x\n",
                    ch);
            }
            else {
                if(esc) {
                    ch ^= 0x20;
                    esc = 0;
                }

                /* Update our FCS */
                fcs = (fcs >> 8) ^ fcstab[(fcs ^ ch) & 0xFF];

                switch(expect) {
                    case EXPECT_FLAGSEQ:
                        DBG("ppp: Got data byte while expecting flag sequence, "
                            "dropping %02x\n", ch);

                        fcs = INITIAL_FCS;
                        break;

                    case EXPECT_CONTROL:
                        if(ch == CONTROL_FIELD) {
                            /* We got the correct control field, move onto
                               data. */
                            expect = EXPECT_DATA;
                        }
                        else {
                            /* Something is probably wrong, so go ahead and drop
                               the packet now. */
                            expect = EXPECT_FLAGSEQ;
                            ppp_recvbuf_len = 0;
                            fcs = INITIAL_FCS;

                            DBG("ppp: Dropping packet with unexpected control "
                                "field: %02x\n", ch);
                        }
                        break;

                    case EXPECT_ADDRESS:
                        if(ch == ADDRESS_FIELD) {
                            /* We got the address byte, next we should get the
                               control byte. */
                            expect = EXPECT_CONTROL;
                            break;
                        }
                        else {
                            /* Otherwise, the address/control fields were
                               hopefully compressed. Check the flags set by LCP
                               to make sure. */
                            expect = EXPECT_DATA;
                            __fallthrough;
                        }

                    case EXPECT_DATA:
                        if(ppp_recvbuf_len < PPP_MRU + 4) {
                            ppp_recvbuf[ppp_recvbuf_len++] = ch;
                        }
                        else {
                            /* We've gone beyond the MRU, so bail. */
                            expect = EXPECT_FLAGSEQ;
                            ppp_recvbuf_len = 0;
                            fcs = INITIAL_FCS;

                            DBG("ppp: Dropping packet with length greater than "
                                "the configured MRU\n");
                        }
                        break;
                }
            }
        }

check_timeouts:
        /* Check if there are any timeouts on any of the protocols. */
        now = timer_ms_gettime64();
        if(waiting_thd && negotiation_deadline && now >= negotiation_deadline) {
            _ppp_enter_phase(PPP_PHASE_DEAD);
            conn_rv = -ETIMEDOUT;
        }
        if(ppp_state.phase == PPP_PHASE_DEAD) {
            mutex_unlock(&mutex);
            break;
        }

        TAILQ_FOREACH(i, &protocols, entry) {
            if(i->check_timeouts)
                i->check_timeouts(i, now);
            if(ppp_state.phase == PPP_PHASE_DEAD)
                break;
        }

        mutex_unlock(&mutex);
        thd_pass();
    }

    mutex_lock(&mutex);
    if(net_default_dev == &ppp_if)
        net_set_default(previous_if);
    mutex_unlock(&mutex);
    return NULL;
}

/* Register a PPP protocol handler */
int ppp_add_protocol(ppp_protocol_t *hnd) {
    if(hnd->init) {
        if(hnd->init(hnd))
            return -1;
    }

    /* XXXX: Probably should look for duplicates. Oh well. */
    TAILQ_INSERT_TAIL(&protocols, hnd, entry);

    return 0;
}

int ppp_del_protocol(ppp_protocol_t *hnd) {
    /* This is usually called from the protocol shutdown, so assume that the
       protocol is already shutting down and just remove it from the list. */
    TAILQ_REMOVE(&protocols, hnd, entry);

    return 0;
}

int ppp_set_device(ppp_device_t *dev) {
    mutex_lock(&mutex);

    if(!ppp_state.initted) {
        mutex_unlock(&mutex);
        return -1;
    }

    if(ppp_state.phase != PPP_PHASE_DEAD || ppp_state.thd || joining || connecting) {
        errno = EBUSY;
        mutex_unlock(&mutex);
        return -1;
    }

    if(ppp_state.device && dev) {
        errno = EBUSY;
        mutex_unlock(&mutex);
        return -1;
    }
    ppp_state.device = dev;
    mutex_unlock(&mutex);

    return 0;
}

int ppp_set_login(const char *username, const char *password) {
    char *un = NULL, *pw = NULL;

    mutex_lock(&mutex);

    if(!ppp_state.initted) {
        mutex_unlock(&mutex);
        return -1;
    }

    /* PAP length fields are one octet. Keep credentials stable for retries. */
    if(joining || connecting || ppp_state.thd) {
        mutex_unlock(&mutex);
        errno = EBUSY;
        return -1;
    }
    if((username && strlen(username) > 255) || (password && strlen(password) > 255)) {
        mutex_unlock(&mutex);
        errno = EINVAL;
        return -1;
    }
    if(username) {
        if(!(un = (char *)malloc(strlen(username) + 1))) {
            mutex_unlock(&mutex);
            return -1;
        }

        strcpy(un, username);
    }

    if(password) {
        if(!(pw = (char *)malloc(strlen(password) + 1))) {
            if(username)
                free(un);
            mutex_unlock(&mutex);
            return -1;
        }

        strcpy(pw, password);
    }

    /* Clean up any existing values. */
    free(ppp_state.username);
    free(ppp_state.passwd);

    /* Save the new values into the ppp state. */
    ppp_state.username = un;
    ppp_state.passwd = pw;

    mutex_unlock(&mutex);

    return 0;
}

int ppp_set_networks(uint32_t networks, uint64_t interface_id) {
    mutex_lock(&mutex);
    if(!ppp_state.initted || !networks || (networks & ~(PPP_NETWORK_IPV4 | PPP_NETWORK_IPV6)) ||
       ((networks & PPP_NETWORK_IPV6) && !interface_id)) {
        mutex_unlock(&mutex);
        errno = EINVAL;
        return -1;
    }
    if(ppp_state.thd || joining || connecting) {
        mutex_unlock(&mutex);
        errno = EBUSY;
        return -1;
    }
    ppp_state.networks = networks;
    ppp_state.iid = interface_id;
    mutex_unlock(&mutex);
    return 0;
}

uint32_t ppp_get_networks(void) {
    mutex_lock(&mutex);
    uint32_t opened = ppp_state.opened;
    mutex_unlock(&mutex);
    return opened;
}

/* Called under the PPP worker mutex after both Configure-Acks. */
void _ppp_network_up(uint32_t family) {
    if(ppp_state.phase != PPP_PHASE_NETWORK)
        return;
    ppp_state.opened |= family;
    if(waiting_thd && ppp_state.opened == ppp_state.networks) {
        conn_rv = 0;
        sem_signal(&established_sem);
        waiting_thd = NULL;
    }
}

uint32_t ppp_get_flags(void) {
    return ppp_state.our_flags;
}

uint32_t ppp_get_peer_flags(void) {
    return ppp_state.peer_flags;
}

void ppp_set_flags(uint32_t flags) {
    ppp_state.our_flags = flags;
}

int _ppp_enter_phase(int phase) {
    int old;
    ppp_protocol_t *i;

    if(phase < PPP_PHASE_DEAD || phase > PPP_PHASE_TERMINATE)
        return -1;

    DBG("ppp: entering phase %s\n", phases[phase - 1]);

    mutex_lock(&mutex);

    if(!ppp_state.initted) {
        mutex_unlock(&mutex);
        return -1;
    }

    /* XXXX: We should probably check that this is a valid phase transition, but
       that's not all that important... Probably. */
    old = ppp_state.phase;
    ppp_state.phase = phase;
    if(phase != PPP_PHASE_NETWORK) {
        ppp_state.opened = 0;
        tx_head = tx_count = 0;
    }

    /* Let each protocol know, if they care to monitor phase transitions. */
    if(phase != old) {
        TAILQ_FOREACH(i, &protocols, entry) {
            if(i->enter_phase)
                i->enter_phase(i, old, phase);
            if(ppp_state.phase != phase)
                break;
        }
    }

    /* See if we need to wake up a thread that may be waiting for link
       establishment... */
    if(waiting_thd && (phase == PPP_PHASE_TERMINATE || phase == PPP_PHASE_DEAD)) {
        conn_rv = -1;
        sem_signal(&established_sem);
        waiting_thd = NULL;
    }

    mutex_unlock(&mutex);
    return 0;
}

int ppp_connect(void) {
    return ppp_connect_timed(0);
}

int ppp_connect_timed(uint32_t negotiation_ms) {
    mutex_lock(&mutex);

    /* Make sure the library is initted to start with. */
    if(!ppp_state.initted) {
        mutex_unlock(&mutex);
        return -1;
    }

    /* Make sure we aren't already connected. */
    if(ppp_state.phase != PPP_PHASE_DEAD || ppp_state.thd || joining || connecting) {
        errno = EBUSY;
        mutex_unlock(&mutex);
        return -1;
    }

    /* INIT_NET can run before a modem-only machine has any interface.
       Now that ppp_if is registered, start the same socket core without DHCP. */
    if(!ppp_state.device || net_init_no_dhcp() < 0) {
        mutex_unlock(&mutex);
        return -1;
    }
    if(net_default_dev == &ppp_if)
        net_set_default(NULL);
    if(ppp_state.device->detect(ppp_state.device) < 0 ||
       ppp_state.device->init(ppp_state.device) < 0) {
        mutex_unlock(&mutex);
        return -1;
    }

    if(ppp_state.device->flags & PPP_DEVICE_PACKET) {
        ppp_state.our_flags &= ~(PPP_FLAG_ACCOMP | PPP_FLAG_PCOMP);
        ppp_state.our_flags |= PPP_FLAG_NO_ACCM | PPP_FLAG_WANT_MRU;
        ppp_if.mtu = ppp_state.peer_mru = 1492;
        if(!negotiation_ms)
            negotiation_ms = 30000;
    }
    negotiation_deadline = negotiation_ms ? timer_ms_gettime64() + negotiation_ms : 0;
    previous_if = net_default_dev;
    /* Start the PPP thread, which will establish the connection for us. */
    if(!(ppp_state.thd = thd_create(0, &ppp_main, NULL))) {
        if(ppp_state.device->shutdown && !ppp_state.device->shutdown(ppp_state.device))
            ppp_state.device = NULL;
        mutex_unlock(&mutex);
        return -1;
    }

    ppp_if.flags |= NETIF_RUNNING;
    connecting = true;

    /* Wait for the link to be established. */
    waiting_thd = thd_get_current();
    conn_rv = 0;
    mutex_unlock(&mutex);
    sem_wait(&established_sem);
    mutex_lock(&mutex);
    connecting = false;
    int rc = conn_rv;
    if(!rc && ppp_state.phase == PPP_PHASE_NETWORK && ppp_state.opened == ppp_state.networks)
        net_set_default(&ppp_if);
    else {
        errno = rc == -ETIMEDOUT || rc == -ECANCELED ? -rc : ENETDOWN;
        rc = -1;
    }
    mutex_unlock(&mutex);
    return rc;
}

static int ppp_if_dummy(netif_t *self) {
    (void)self;
    return 0;
}

static int ppp_close(bool unregister);

/* netcore walks the device list during quiescence. Leave its links intact. */
static int ppp_if_stop(netif_t *self) {
    (void)self;
    return ppp_close(false);
}

static int ppp_if_tx(netif_t *self, const uint8_t *data, int len, int blocking) {
    if(!data || len < 20 || len > self->mtu || len > PPP_MRU)
        return NETIF_TX_ERROR;
    uint16_t protocol;
    if((data[0] >> 4) == 4)
        protocol = PPP_PROTOCOL_IPv4;
    else if((data[0] >> 4) == 6 && len >= 40)
        protocol = PPP_PROTOCOL_IPv6;
    else
        return NETIF_TX_ERROR;
    if(blocking)
        return ppp_send(data, len, protocol);

    if(mutex_trylock(&mutex))
        return NETIF_TX_AGAIN;
    int rc;
    if(!ppp_state.initted || !ppp_state.device || !network_open(protocol))
        rc = NETIF_TX_ERROR;
    else if(tx_count == PPP_TX_SLOTS)
        rc = NETIF_TX_AGAIN;
    else {
        unsigned pos = (tx_head + tx_count) % PPP_TX_SLOTS;
        memcpy(pending[pos].data, data, len);
        pending[pos].len = len;
        pending[pos].protocol = protocol;
        ++tx_count;
        rc = NETIF_TX_OK;
    }
    mutex_unlock(&mutex);
    return rc;
}

static int ppp_if_set_flags(netif_t *self, uint32_t flags_and, uint32_t flags_or) {
    self->flags = (self->flags & flags_and) | flags_or;
    return 0;
}


static int ppp_if_set_mc(netif_t *self, const uint8_t *list, int count) {
    (void)self;
    (void)list;
    (void)count;

    /* No multicasting on ppp... */
    return 0;
}

/* KOS Network interface. */
static netif_t ppp_if = {
    { 0 },
    "ppp",
    "Point-to-Point Protocol",
    0,                          /* index */
    0,                          /* dev_id */
    NETIF_NOETH,                /* flags */
    { 0, 0, 0, 0, 0, 0 },       /* MAC address */
    { 0, 0, 0, 0 },             /* IPv4 address */
    { 255, 255, 255, 255 },     /* netmask */
    { 0, 0, 0, 0 },             /* gateway */
    { 0, 0, 0, 0 },             /* broadcast */
    { 0, 0, 0, 0 },             /* dns */
    1496,                       /* mtu */
    IN6ADDR_ANY_INIT,           /* ip6_lladdr */
    NULL,                       /* ip6_addrs */
    0,                          /* ip6_addr_count */
    IN6ADDR_ANY_INIT,           /* ip6_gateway */
    0,                          /* mtu6 */
    255,                        /* hop_limit */
    &ppp_if_dummy,              /* detect */
    &ppp_if_dummy,              /* init */
    &ppp_if_dummy,              /* shutdown */
    &ppp_if_dummy,              /* start */
    &ppp_if_stop,               /* stop */
    &ppp_if_tx,                 /* tx */
    &ppp_if_dummy,              /* tx_commit */
    &ppp_if_dummy,              /* rx_poll */
    &ppp_if_set_flags,          /* set_flags */
    &ppp_if_set_mc              /* set_mc */
};

int ppp_init(void) {
    mutex_lock(&mutex);

    if(ppp_state.initted) {
        mutex_unlock(&mutex);
        return -1;
    }

    memset(&ppp_state, 0, sizeof(ppp_state));
    ppp_recvbuf_len = 0;
    memset(ppp_if.ip_addr, 0, sizeof(ppp_if.ip_addr));
    memset(ppp_if.gateway, 0, sizeof(ppp_if.gateway));
    memset(ppp_if.dns, 0, sizeof(ppp_if.dns));
    ppp_if.mtu = 1496;
    ppp_state.networks = PPP_NETWORK_IPV4;
    ppp_if.ip6_lladdr = in6addr_any;
    ppp_if.ip6_gateway = in6addr_any;
    ppp_if.mtu6 = 0;
    ppp_if.hop_limit = 255;

    ppp_state.initted = 1;
    ppp_state.state = PPP_STATE_INITIAL;
    ppp_state.phase = PPP_PHASE_DEAD;

    /* Make sure that the escape and flag characters are always escaped. */
    set_accm_bit(ppp_state.out_accm, ESCAPE_CHAR);
    set_accm_bit(ppp_state.out_accm, FLAG_SEQUENCE);
    set_accm_bit(ppp_state.in_accm, ESCAPE_CHAR);
    set_accm_bit(ppp_state.in_accm, FLAG_SEQUENCE);
    ppp_state.out_accm[0] = 0xffffffff;
    ppp_state.peer_mru = 1500;
    ppp_state.netif = &ppp_if;

    /* Initialize a few sane defaults for the LCP configuration. */
    ppp_state.our_magic = time(NULL);
    ppp_state.our_flags = PPP_FLAG_ACCOMP |
        PPP_FLAG_MAGIC_NUMBER;

    /* Initialize all the protocols that are included in the library. */
    _ppp_lcp_init(&ppp_state);
    _ppp_pap_init(&ppp_state);
    _ppp_chap_init(&ppp_state);
    _ppp_ipcp_init(&ppp_state);
    _ppp_ipv6cp_init(&ppp_state);

    /* Add us to netcore. */
    if(net_reg_device(&ppp_if) < 0) {
        while(!TAILQ_EMPTY(&protocols))
            ppp_del_protocol(TAILQ_FIRST(&protocols));
        ppp_state.initted = 0;
        mutex_unlock(&mutex);
        return -1;
    }

    mutex_unlock(&mutex);
    return 0;
}

int ppp_shutdown(void) {
    return ppp_close(true);
}

static int ppp_close(bool unregister) {
    ppp_protocol_t *i, *next;

    if(irq_inside_int()) {
        errno = EPERM;
        return -1;
    }
    mutex_lock(&mutex);
    if(!ppp_state.initted || connecting || joining || ppp_state.thd == thd_get_current()) {
        errno = !ppp_state.initted ? EINVAL : EBUSY;
        mutex_unlock(&mutex);
        return -1;
    }
    joining = true;
    if(ppp_state.thd) {
        _ppp_enter_phase(PPP_PHASE_DEAD);
        mutex_unlock(&mutex);
        int rc = thd_join(ppp_state.thd, NULL);
        mutex_lock(&mutex);
        if(rc < 0) {
            joining = false;
            mutex_unlock(&mutex);
            return -1;
        }
        ppp_state.thd = NULL;
    }
    if(ppp_state.device && ppp_state.device->shutdown &&
       ppp_state.device->shutdown(ppp_state.device) < 0) {
        joining = false;
        mutex_unlock(&mutex);
        return -1;
    }
    if(net_default_dev == &ppp_if)
        net_set_default(NULL);
    ppp_if.flags &= ~NETIF_RUNNING;

    /* Shut down any protocols that are still up. */
    i = TAILQ_FIRST(&protocols);
    while(i) {
        next = TAILQ_NEXT(i, entry);

        if(i->shutdown)
            i->shutdown(i);
        else
            ppp_del_protocol(i);

        i = next;
    }

    tx_head = tx_count = 0;
    ppp_state.initted = 0;

    free(ppp_state.username);
    free(ppp_state.passwd);
    ppp_state.username = ppp_state.passwd = NULL;
    free(ppp_if.ip6_addrs);
    ppp_if.ip6_addrs = NULL;
    ppp_if.ip6_addr_count = 0;
    joining = false;
    if(unregister)
        net_unreg_device(&ppp_if);

    mutex_unlock(&mutex);
    return 0;
}
