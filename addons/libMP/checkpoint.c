/* KallistiOS ##version##
   Optional synchronization at a deterministic game-selected tick. */
#include "lan_internal.h"
#include <errno.h>
#include <string.h>

enum { CHECK = 4, REQUEST, PART, ACK, PREFIX = 32, BLOCK = 320, RETRY = 40 };

static int send_control(mp_lan_t *lan, uint8_t kind, uint32_t tick, uint32_t bytes,
                        uint32_t crc, uint32_t offset, size_t count) {
    uint8_t packet[PREFIX + BLOCK];
    packet[3] = kind;
    put32(packet + 16, tick);
    put32(packet + 20, bytes);
    put32(packet + 24, crc);
    put32(packet + 28, offset);
    if(count)
        memcpy(packet + PREFIX, lan->sync.data + offset, count);
    return mp_send_packet(lan, &lan->peer, lan->remote, packet, PREFIX + count);
}

static int handle(mp_lan_t *lan, const uint8_t *buf, size_t size) {
    mp_sync_t *s = &lan->sync;
    uint8_t kind = buf[3];
    if(size < PREFIX || (kind != PART && size != PREFIX))
        return 0;
    uint32_t tick = get32(buf + 16), bytes = get32(buf + 20);
    uint32_t crc = get32(buf + 24), offset = get32(buf + 28);

    /* The original ACK may have been lost. Answer even during later
       gameplay without retaining the caller's checkpoint storage. */
    if(!lan->host && kind == CHECK && bytes && tick == s->ack_tick &&
       bytes == s->ack_bytes && crc == s->ack_crc)
        return send_control(lan, ACK, tick, bytes, crc, 0, 0);
    if(!s->data || s->done || tick != s->tick || bytes != s->bytes)
        return 0;
    if(lan->host && kind == ACK && crc == s->crc) {
        s->repair |= offset == bytes;
        s->done = true;
        return 0;
    }
    if(!lan->host && kind == CHECK && !s->repair) {
        s->done = crc == s->crc;
        s->repair = !s->done;
        s->crc = crc;
        s->retry = 0;
        return 0;
    }
    if(crc != s->crc || offset >= bytes || offset % BLOCK)
        return 0;
    uint32_t count = bytes - offset < BLOCK ? bytes - offset : BLOCK;
    if(lan->host && kind == REQUEST) {
        s->repair = true;
        if(offset + count > s->offset)
            s->offset = offset + count;
        return send_control(lan, PART, tick, bytes, crc, offset, count);
    }
    if(!lan->host && s->repair && kind == PART && offset == s->offset &&
       size == PREFIX + count) {
        memcpy(s->data + offset, buf + PREFIX, count);
        s->offset += count;
        s->retry = 0;
        if(s->offset == bytes) {
            if(mp_crc32(s->data, bytes) != s->crc) {
                errno = EBADMSG;
                return -1;
            }
            s->done = true;
        }
    }
    return 0;
}

int mp_lan_checkpoint(mp_lan_t *lan, void *data, size_t bytes, uint64_t now) {
    if(!lan || !data || !bytes || bytes > UINT32_MAX || !lan->remote ||
       lan->frozen || lan->buffered) {
        errno = EINVAL;
        return -1;
    }
    if(lan->error) {
        errno = lan->error;
        return -1;
    }
    mp_sync_t *s = &lan->sync;
    uint32_t tick = lan->history ? lan->history->tick : lan->frame.tick;
    if(!s->data) {
        if(!tick || tick == s->tick || (lan->history && lan->history->known != tick)) {
            errno = EINVAL;
            return -1;
        }
        lan->control = handle;
        s->data = data;
        s->bytes = bytes;
        s->tick = tick;
        s->crc = mp_crc32(data, bytes);
        s->offset = 0;
        s->repair = s->done = false;
        s->progress = now;
        s->retry = lan->retry = 0;
    }
    else if(s->data != data || s->bytes != bytes) {
        errno = EBUSY;
        return -1;
    }

    uint32_t before = s->offset;
    if(now - s->progress >= 5000) {
        errno = ETIMEDOUT;
        goto failed;
    }
    if(mp_lan_receive(lan) < 0)
        goto failed;
    if(s->offset != before)
        s->progress = now;
    if(!s->done) {
        /* Keep the last input available until the peer reaches this tick. */
        if(mp_lan_send(lan, now) < 0)
            goto failed;
        if(now >= s->retry && (lan->host || s->repair)) {
            if(send_control(lan, lan->host ? CHECK : REQUEST, tick, bytes,
                            s->crc, s->offset, 0) < 0)
                goto failed;
            s->retry = now + RETRY;
        }
        return MP_CHECK_PENDING;
    }
    if(!lan->host) {
        int sent = send_control(lan, ACK, tick, bytes, s->crc, s->offset, 0);
        if(sent < 0)
            goto failed;
        if(!sent)
            return MP_CHECK_PENDING;
        s->ack_tick = tick;
        s->ack_bytes = bytes;
        s->ack_crc = s->crc;
    }
    lan->since = now;
    s->data = NULL;
    return s->repair ? MP_CHECK_REPAIRED : MP_CHECK_MATCH;

failed:
    lan->error = errno;
    s->data = NULL;
    return -1;
}
