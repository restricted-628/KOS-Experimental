/* KallistiOS ##version##

   maple_queue.c
   Copyright (C) 2002 Megan Potter
   Copyright (C) 2015 Lawrence Sebald
   Copyright (C) 2026 Joseph Black
 */

#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <assert.h>
#include <string.h>

#include <dc/maple.h>
#include <dc/memory.h>

#include <kos/cache.h>
#include <kos/irq.h>
#include <kos/thread.h>

/* Send all queued frames */
void maple_queue_flush(void) {
    int             cnt;
    uint32_t        *out, *last;
    maple_frame_t   *i;

    cnt = 0;
    out = (uint32_t *)maple_state.dma_buffer;
    last = NULL;

    /* A gun descriptor must own the DMA list. It leaves the selected port
       monitoring for the remainder of the video field, so any descriptor in
       front of it shortens the usable scan range. Keep ordinary frames UNSENT
       and service them after the capture completes. */
    if(maple_state.gun_port > -1) {
        maple_state.gun_active_port = maple_state.gun_port;
        maple_state.gun_port = -1;

        last = out;
        *out++ = 0x200 | (maple_state.gun_active_port << 16);
        *out++ = 0;
        *out++ = 0;
        cnt = 1;
    }
    else {
        /* Go through and process each frame... */
        TAILQ_FOREACH(i, &maple_state.frame_queue, frameq) {
            /* Is this frame stale? */
            if(i->state != MAPLE_FRAME_UNSENT)
                continue;

            /* Two DMA words and the wire header precede each payload. */
            size_t used = out - (uint32_t *)maple_state.dma_buffer;
            if(used + 3 + (size_t)i->length > MAPLE_DMA_SIZE / sizeof(*out))
                break;

            i->state = MAPLE_FRAME_SENT;

            /* Save the last descriptor head for the "last" flag */
            last = out;

            /* First word: message length and destination port */
            *out++ = i->length | (i->dst_port << 16);

            /* Second word: receive buffer physical address */
            *out++ = ((uint32_t)i->recv_buf) & MEM_AREA_CACHE_MASK;

            /* Third word: command, addressing, packet length */
            *out++ = (i->cmd & 0xff) | (maple_addr(i->dst_port, i->dst_unit) << 8)
                     | ((i->dst_port << 6) << 16)
                     | ((uint32_t)i->length << 24);

            /* Finally, parameter words, if any */
            if(i->length > 0) {
                memcpy(out, i->send_buf, i->length * 4);
                out += i->length;
            }

            cnt++;
        }
    }

    /* Did we actually do anything...? */
    if(cnt > 0) {
        /* Tack on the "last" bit to the last one */
        assert(last != NULL);
        *last |= 0x80000000;

        /* Start a DMA transfer */
        maple_dma_addr(maple_state.dma_buffer);
        maple_dma_start();
        maple_state.dma_in_progress = 1;
    }
}

/* Submit a frame for queueing; see header for notes */
int maple_queue_frame(maple_frame_t *frame) {
    irq_mask_t save = 0;

    if(!frame || (unsigned)frame->length > UINT8_MAX ||
       (frame->length && !frame->send_buf))
        return -1;

    /* If we're not running inside an interrupt, then disable interrupts
       so the list won't change underneath us */
    if(!irq_inside_int())
        save = irq_disable();

    if(frame->queued) {
        if(!irq_inside_int())
            irq_restore(save);
        return -1;
    }

    /* Assign it a device, if applicable */
    frame->dev = maple_enum_dev(frame->dst_port, frame->dst_unit);

    /* Put it on the queue */
    TAILQ_INSERT_TAIL(&maple_state.frame_queue, frame, frameq);
    frame->queued = 1;

    /* Restore interrupts */
    if(!irq_inside_int())
        irq_restore(save);

    return 0;
}

/* Remove a used frame from the queue */
int maple_queue_remove(maple_frame_t *frame) {
    irq_mask_t save = 0;

    /* Don't remove twice */
    if(!frame->queued)
        return -1;

    /* If we're not running inside an interrupt, then disable interrupts
       so the list won't change underneath us */
    if(!irq_inside_int())
        save = irq_disable();

    /* Remove it from the queue */
    TAILQ_REMOVE(&maple_state.frame_queue, frame, frameq);
    frame->queued = 0;

    /* Restore interrupts */
    if(!irq_inside_int())
        irq_restore(save);

    return 0;
}

/* Initialize a new frame to prepare it to be placed on the queue; call
   this _before_ you fill it in */
/* Note on buffer alignments:
   As before, with the old maple system, if I 32-byte align everything
   then some memory seems to get overwritten before/after the buffer. In
   the old system I put it inside a big chunk of memory so it couldn't do
   that, and that seems to be the only working fix here too. *shrug* */
void maple_frame_init(maple_frame_t *frame) {

    assert(frame->state == MAPLE_FRAME_UNSENT);
    assert(!frame->queued);

    /* The reply is DMA'd into the buffer and read through P2, but the frame
       usually lives in calloc()ed memory that was zeroed through the cache.
       A dirty line evicted after the DMA would overwrite the reply, so write
       those lines back and drop them before the buffer is used. */
    dcache_purge_range(((uintptr_t)frame->recv_buf_arr & MEM_AREA_CACHE_MASK) |
                       MEM_AREA_P1_BASE, sizeof(frame->recv_buf_arr));

    /* Setup the buffer pointer (32-byte align and force -> P2) */
    uint32_t buf_ptr = __align_up((uint32_t)frame->recv_buf_arr, 32);

    if(__is_defined(MAPLE_DMA_DEBUG))
        buf_ptr += 512;

    buf_ptr = (buf_ptr & MEM_AREA_CACHE_MASK) | MEM_AREA_P2_BASE;
    frame->recv_buf = (uint8_t *)buf_ptr;

    /* Clear out the receive buffer */
    if(__is_defined(MAPLE_DMA_DEBUG))
        maple_sentinel_setup(frame->recv_buf - 512, 1024 + 1024);
    else
        memset(frame->recv_buf, 0, 1024);

    /* Initialize other state stuff */
    frame->cmd = -1;
    frame->dst_port = frame->dst_unit = 0;
    frame->length = 0;
    frame->queued = 0;
    frame->dev = NULL;
    frame->send_buf = (uint32_t *)frame->recv_buf;
    frame->callback = NULL;
}

/* Lock a frame so that someone else can't use it in the mean time; if the
   frame is already locked, an error will be returned. */
int maple_frame_trylock(maple_frame_t *frame) {
    int oldstate = MAPLE_FRAME_VACANT;

    if(atomic_compare_exchange_strong(&frame->state, &oldstate,
                                      MAPLE_FRAME_UNSENT))
        return 0;

    return -1;
}

static int maple_wait_frame_lock(maple_frame_t *frm) {
    return maple_frame_trylock(frm) == 0;
}

int maple_frame_lock(maple_frame_t *frame) {
    thd_poll((thd_cb_t)maple_wait_frame_lock, frame, 0);

    return 0;
}

/* Unlock a frame */
void maple_frame_unlock(maple_frame_t *frame) {
    assert(frame->state == MAPLE_FRAME_RESPONDED);
    frame->state = MAPLE_FRAME_VACANT;
}

/* Append a variable-length name directly in the device frame so a long
   path does not require a second packet on the caller's stack. */
static int queue_function(maple_device_t *dev, uint8_t command, uint32_t function,
                          const void *payload, size_t words, const char *name,
                          size_t length, maple_command_callback_t callback) {
    irq_disable_scoped();
    if(!dev->valid || maple_enum_dev(dev->port, dev->unit) != dev)
        return MAPLE_EINVALID;
    if(!(dev->info.functions & function))
        return MAPLE_ENOTSUPP;

    maple_frame_t *frame = &dev->frame;
    if(maple_frame_trylock(frame) < 0)
        return MAPLE_EAGAIN;

    maple_frame_init(frame);
    /* An AGAIN response overwrites only the first word. Keep the request
       after that header so the IRQ retry can reuse it unchanged. */
    frame->send_buf++;
    frame->send_buf[0] = function;
    if(words)
        memcpy(frame->send_buf + 1, payload, words * sizeof(uint32_t));
    if(name) {
        uint32_t *path = frame->send_buf + 1 + words;
        path[length / 4] = 0;
        memcpy(path, name, length);
        words += length / 4 + 1;
    }
    frame->length = (int)words + 1;
    frame->cmd = command;
    frame->dst_port = dev->port;
    frame->dst_unit = dev->unit;
    frame->callback = callback;
    if(maple_queue_frame(frame) < 0) {
        frame->state = MAPLE_FRAME_RESPONDED;
        maple_frame_unlock(frame);
        return MAPLE_EFAIL;
    }
    return MAPLE_EOK;
}

int maple_queue_function(maple_device_t *dev, uint8_t command, uint32_t function,
                         const void *payload, size_t words,
                         maple_command_callback_t callback) {
    if(!dev || !command || command == UINT8_MAX || !function ||
       (function & (function - 1)) || words > 254 || (words && !payload))
        return MAPLE_EINVALID;

    return queue_function(dev, command, function, payload, words, NULL, 0, callback);
}

int maple_queue_exchange(maple_device_t *dev, maple_exchange_command_t command,
                         uint8_t media, uint16_t value, const char *name,
                         maple_command_callback_t callback) {
    uint8_t args[4];
    size_t length = 0;
    bool named = command == MAPLE_EXCHANGE_OPEN || command == MAPLE_EXCHANGE_CHDIR;

    if(!dev || named != (name != NULL))
        return MAPLE_EINVALID;
    args[0] = media;
    args[1] = args[2] = args[3] = 0;
    switch(command) {
        case MAPLE_EXCHANGE_ENTRY:
            args[2] = value >> 8;
            args[3] = (uint8_t)value;
            break;
        case MAPLE_EXCHANGE_CLOSE:
        case MAPLE_EXCHANGE_READ:
            if(value > UINT8_MAX)
                return MAPLE_EINVALID;
            args[1] = (uint8_t)value;
            break;
        case MAPLE_EXCHANGE_OPEN:
        case MAPLE_EXCHANGE_CHDIR: {
            length = strnlen(name, 253 * 4);
            if(value || length == 253 * 4)
                return MAPLE_EINVALID;
            break;
        }
        case MAPLE_EXCHANGE_STATUS:
            if(value)
                return MAPLE_EINVALID;
            break;
        default:
            return MAPLE_EINVALID;
    }
    return queue_function(dev, command, MAPLE_FUNC_EXCHANGE, args, 1,
                          name, length, callback);
}
