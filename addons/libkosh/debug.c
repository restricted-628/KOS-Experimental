/* KallistiOS: developer commands, absent from the default registry. */
#include "debug.h"
#include <dc/maple.h>
#include <dc/maple/purupuru.h>
#include <dc/maple/vmu.h>
#include <dc/scif.h>
#include <sys/fenv.h>
#include <errno.h>
#include <malloc.h>
#include <stdlib.h>
#include <string.h>

static int fail(int error) {
    errno = error;
    return -1;
}

static int device(const char *op, const char *slot) {
    if(strlen(slot) != 2 || slot[0] < 'A' || slot[0] >= 'A'+MAPLE_PORT_COUNT ||
       slot[1] < '0' || slot[1] >= '0'+MAPLE_UNIT_COUNT) return fail(EINVAL);
    maple_device_t *dev = maple_enum_dev(slot[0]-'A',slot[1]-'0');
    if(!dev) return fail(ENODEV);
    int rc;
    if(!strcmp(op,"rumble")) {
        if(!(dev->info.functions & MAPLE_FUNC_PURUPURU)) return fail(ENOTSUP);
        purupuru_effect_config_t pulse = {.unit=1,.power=3,.frequency=26};
        purupuru_effect_t effect;
        if(purupuru_effect_encode(&pulse,&effect)) return fail(EINVAL);
        rc = purupuru_rumble(dev,&effect);
    }
    else if(!strcmp(op,"lcd") || !strcmp(op,"blank")) {
        if(!(dev->info.functions & MAPLE_FUNC_LCD)) return fail(ENOTSUP);
        uint8_t bitmap[32][6] = {{0}};
        if(!strcmp(op,"lcd"))
            for(int y=0; y<32; ++y)
                for(int x=0; x<6; ++x)
                    bitmap[y][x] = ((y/4+x)&1) ? 0xf0 : 0x0f;
        rc = vmu_draw_lcd(dev,bitmap);
    }
    else return fail(EINVAL);
    if(rc == MAPLE_EOK) return 0;
    return fail(rc == MAPLE_EAGAIN ? EAGAIN : EIO);
}

static void restore(kosh_debug_t *d) {
    if(!d->changed_traps) return;
    fedisableexcept(FE_ALL_EXCEPT);
    feenableexcept(d->saved_traps);
    d->changed_traps = false;
}

static int traps(kosh_debug_t *d, int argc, const char *const argv[]) {
    if(argc == 2 && !strcmp(argv[1],"restore")) restore(d);
    else if(argc == 3 && !strcmp(argv[1],"set")) {
        char *end;
        long mask = strtol(argv[2],&end,0);
        if(end == argv[2] || *end || (mask & ~FE_ALL_EXCEPT)) return fail(EINVAL);
        if(!d->changed_traps) d->saved_traps = fegetexcept();
        d->changed_traps = true;
        fedisableexcept(FE_ALL_EXCEPT);
        feenableexcept(mask);
    }
    else if(argc != 1) return fail(EINVAL);
    kosh_console_printf(d->console,"FPU flags %#x   traps %#x\n",
                        fetestexcept(FE_ALL_EXCEPT),fegetexcept());
    return 0;
}

static int serial(kosh_debug_t *d, int argc, const char *const argv[]) {
    kosh_console_t *c = d->console;
    kosh_serial_t *b = kosh_serial_attached(c);
    if(b && b != &d->serial) return fail(EBUSY);
    if(argc == 2 && !strcmp(argv[1],"off")) {
        kosh_serial_attach(c,NULL,false);
        return 0;
    }
    scif_status_t status;
    if(scif_get_status(&status)) return -1;
    if(argc == 1) {
        kosh_console_printf(c,"%s   %lu baud   TX pending %u lost %u   RX lost %lu\n",
            !b ? "Off" : b->duplex ? "Duplex" : "TX", (unsigned long)status.actual_baud,
            b ? b->used : 0, b ? b->dropped : 0, (unsigned long)status.receive_dropped);
        return 0;
    }
    if(argc == 3 && !strcmp(argv[1],"baud")) {
        if(b) return fail(EBUSY);
        char *end;
        long rate = strtol(argv[2],&end,10);
        if(end == argv[2] || *end || rate <= 0) return fail(EINVAL);
        scif_config_t config = {.baud=rate,.data_bits=8,.stop_bits=1,
            .rx_trigger=SCIF_RX_TRIGGER_1,.tx_trigger=SCIF_TX_TRIGGER_8};
        return scif_configure(&config);
    }
    if(argc != 2 || (strcmp(argv[1],"tx") && strcmp(argv[1],"duplex"))) return fail(EINVAL);
    if(!status.enabled) return fail(ENODEV);
    kosh_serial_attach(c,&d->serial,!strcmp(argv[1],"duplex"));
    return 0;
}

static int command(kosh_context_t *ctx, int argc, const char *const argv[], void *data) {
    (void)ctx;
    kosh_debug_t *d = data;
    if(!strcmp(argv[0],"traps")) return traps(d,argc,argv);
    if(!strcmp(argv[0],"serial")) return serial(d,argc,argv);
    if(!strcmp(argv[0],"device") && argc == 3) return device(argv[1],argv[2]);
    if(!strcmp(argv[0],"heap")) {
        if(argc == 2 && !strcmp(argv[1],"dump")) malloc_stats();
        else if(argc != 1) return fail(EINVAL);
        struct mallinfo m = mallinfo();
        kosh_console_printf(d->console,"Arena %d B   live %d B   free %d B in %d chunks\n",
                            m.arena,m.uordblks,m.fordblks,m.ordblks);
        return 0;
    }
    return fail(EINVAL);
}

static const char *const commands[][2] = {
    {"device","device rumble|lcd|blank SLOT   e.g. A1"},
    {"traps","traps [set MASK|restore]   Enabled exceptions can halt the game"},
    {"serial","serial [tx|duplex|off|baud RATE]   Duplex trusts attached host"},
    {"heap","heap [dump]   Dump to debug output, block detail with KM_DBG"}
};

int kosh_debug_attach(kosh_debug_t *d, kosh_console_t *c) {
    if(!d || !c) return fail(EINVAL);
    if(d->console) return fail(EBUSY);
    kosh_context_t *ctx = kosh_console_context(c);
    for(unsigned i=0; i<sizeof(commands)/sizeof(*commands); ++i) {
        if(kosh_command_register(ctx,commands[i][0],commands[i][1],command,d)) {
            int error = errno;
            while(i) kosh_command_unregister(ctx,commands[--i][0]);
            return fail(error);
        }
    }
    d->console = c;
    return 0;
}

void kosh_debug_detach(kosh_debug_t *d) {
    if(!d || !d->console) return;
    restore(d);
    if(kosh_serial_attached(d->console) == &d->serial)
        kosh_serial_attach(d->console,NULL,false);
    for(unsigned i=0; i<sizeof(commands)/sizeof(*commands); ++i)
        kosh_command_unregister(kosh_console_context(d->console),commands[i][0]);
    d->console = NULL;
}
