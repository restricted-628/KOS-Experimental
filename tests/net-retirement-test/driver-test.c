#include "test-shim.h"
#define NETIF_RUNNING 1u
#define NETIF_INITIALIZED 2u
#define NETIF_REGISTERED 4u
#define NETIF_NO_FLAGS 0u
#define DBG_KDEBUG 0
#define ASIC_EVT_CLAIM_INVALID 0
#define GAPS_OWNER_INVALID 0
#define G2_DMA_CHAN_BBA 1
#define G2_DMA_STATE_IDLE 0
#define G2_DMA_STATE_RUNNING 1
#define G2_DMA_STATE_COMPLETE 2
#define G2_DMA_STATE_CANCELLED 3
#define G2_DMA_TO_SH4 0
#define G2_DMA_TO_G2 1
#define MAX_PKTS 8
#define RX_BUFFER_LEN 16384
#define NIC(x) (x)
#define RT_RXBUFHEAD 1
#define RT_RXBUFTAIL 2
#define RT_CHIPCMD 3
#define RT_RXCONFIG 4
#define RT_INTRSTATUS 5
#define RT_INTRMASK 8
#define ASIC_EVT_EXP_PCI 0x0103
#define RT_CMD_TX_ENABLE 1
#define RT_CMD_RX_ENABLE 2
#define RX_CONFIG_DEFAULT 0
#define RT_RXC_APM 1
#define RT_RXC_AB 2
#define DBG_ERROR 1
#define DBG_INFO 2
#define RT_MII_BMSR 6
#define RT_MII_BMCR 7
#define RT_MII_LINK 1
#define RT_MII_RESET 2
#define RT_MII_AN_ENABLE 4
#define RT_MII_AN_START 8
#define RT_INT_RX_OK 1
#define RT_INT_RX_ERR 32
#define RT_INT_RX_ACK (RT_INT_RX_OK | RT_INT_RXBUF_OVERFLOW)
#define RT_INT_TX_OK 2
#define RT_INT_LINK_CHANGE 4
#define RT_INT_RXBUF_OVERFLOW 8
#define RT_INT_TX_ERR 16
#define RT_TXSTATUS0 0x10
#define RT_TXCONFIG 0x40
#define RT_TX_ABORTED 0x40000000u
#define RT_TX_HOST_OWNS 0x2000
#define RT_TX_UNDERRUN 0x4000
#define RT_TX_STATUS_OK 0x8000
#define TX_NB_BUFFERS 4
#define TX_WAIT_MS 5000
#define TX_CLEAR_ABORT 1u
#define TX_CONFIG ((3u << 24) | (6 << 8))
#define TX_THRESHOLD_MAX 48
#define TX_BUFFER_LEN 2048
#define DMA_THRESHOLD 128
#define BBA_TX_WAIT 1
#define BBA_TX_OK 0
#define __is_aligned(p, n) (((p) & ((n) - 1)) == 0)
#define BBA_TX_NOWAIT 0
#define BBA_TX_ERROR -1
#define BBA_TX_AGAIN -2
#define __is_defined(x) 1

typedef struct netif netif_t;
struct netif {
    unsigned flags;
    uint8_t mac_addr[6], ip_addr[4], netmask[4], gateway[4], broadcast[4], dns[4];
    const char *name, *descr;
    unsigned index, dev_id, mtu, ip6_addr_count, mtu6, hop_limit;
    uint8_t ip6_lladdr[16], ip6_gateway[16];
    void *ip6_addrs;
    int (*if_detect)(netif_t *), (*if_init)(netif_t *), (*if_shutdown)(netif_t *);
    int (*if_start)(netif_t *), (*if_stop)(netif_t *), (*if_tx_commit)(netif_t *);
    int (*if_rx_poll)(netif_t *);
    int (*if_tx)(netif_t *, const uint8_t *, int, int);
    int (*if_set_flags)(netif_t *, uint32_t, uint32_t);
    int (*if_set_mc)(netif_t *, const uint8_t *, int);
};
typedef struct { kthread_t *thread; bool live; } kthread_worker_t;
typedef struct { int state, result; bool callback_pending; uint64_t sequence; } g2_dma_status_t;
static netif_t bba_if;
static bool bba_hw_retained, bba_global_closing, bba_lifecycle_busy;
static enum { BBA_STOPPED, BBA_STARTING, BBA_RUNNING, BBA_STOPPING } bba_stage;
static unsigned tx_users, rx_users;
static kthread_t *input_owner;
static bool dma_seen,dma_known;
static uint64_t dma_sequence;
static atomic_bool bba_stopping;
static atomic_int dma_used;
static bool rx_overflow_pending;
static int next_len;
static uint8_t *next_dst,*next_src;
static int bba_irq_claim,gaps_owner,tx_sema;
static bool link_stable, tx_sema_initialized, detect_fail, registration_race;
static unsigned sem_inits, sem_destroys, registrations;
static int rxin,rxout;
static uint32_t rx_size;
static struct {
    unsigned cur_rx, cur_tx, tx_pending, tx_threshold;
    bool tx_retried, tx_long;
    uint8_t mac[6];
} rtl;
static uint32_t tsd[4], txdesc[4] = { 0x6000, 0x6800, 0x7000, 0x7800 };
static unsigned starts, retries, copies;
static int poll_timeout;
static void (*during_copy)(void);
static struct { uint8_t *rxbuff; int offt,pkt_size; } rx_pkt[MAX_PKTS];
static kthread_worker_t worker,*rx_worker;
static int bba_rx_worker_attr;
static void (*eth_rx_callback)(uint8_t *,int);
static bool closing, status_fail, create_fail, poll_fail, hw_init_fail, alloc_fail;
static unsigned destroys,wakes,writes,chains,rx_calls,hw_calls,freed,delivered;
static unsigned irq_status,link_status,phy_writes,irq_acks;
static unsigned ext_reads, ext_held, nic_mask, mask_writes;
static uint32_t bba_external_status(void) {
    ++ext_reads;
    return 4 | ((ext_reads <= ext_held && nic_mask) ? 8 : 0);
}
static void (*during_status)(void);
static g2_dma_status_t dma_status;
static bool is_closed(void) { return closing; }
static int (*dcload_net_retire)(netif_t *);
static bool (*net_shutdown_admission_closed)(void)=is_closed;
static bool arch_net_shutdown_can_wait(void) { return !in_irq && !mask && current && current->state==STATE_RUNNING; }
static kthread_t *thd_worker_get_thread(kthread_worker_t *w) { CHECK(w&&w->live); return w->thread; }
static void (*during_join)(void), (*after_worker_free)(void);
static void thd_worker_destroy(kthread_worker_t *w) {
    CHECK(!mask && current!=w->thread && w->live); ++destroys;
    if(during_join) during_join();
    w->live=false;
    if(after_worker_free) after_worker_free();
}
static void thd_worker_wakeup(kthread_worker_t *w) { CHECK(w&&w->live); ++wakes; }
static void thd_schedule(bool force) { (void)force; }
static kthread_worker_t *thd_worker_create_ex(void *a,void (*fn)(void *),void *d) {
    (void)a;(void)fn;(void)d; if(create_fail)return NULL;
    worker=(kthread_worker_t){&worker_thread,true}; return &worker;
}
static bool thd_poll(int (*fn)(void *),void *d,int timeout) { poll_timeout=timeout; return !poll_fail && fn(d); }
static int g2_dma_get_status(unsigned ch,g2_dma_status_t *s) {
    CHECK(ch==G2_DMA_CHAN_BBA); if(status_fail){errno=ENODEV;memset(s,0,sizeof(*s));return -1;} *s=dma_status;return 0;
}
static bool async_available;
static void (*tx_done)(void *);
static int dma_bytes;
static uint8_t *dma_src;
static int g2_dma_transfer(void *d,void *s,int n,int b,void (*cb)(void *),void *p,int dir,int mode,int ch,int sh) {
    (void)d;(void)s;(void)n;(void)b;(void)cb;(void)p;(void)dir;(void)mode;(void)ch;(void)sh;
    if(dir == G2_DMA_TO_G2) {
        if(!async_available) return -1;
        CHECK(mask && !b && cb && (uintptr_t)s == txdesc[rtl.cur_tx]);
        tx_done=cb;dma_src=d;dma_bytes=n;
    }
    ++chains;dma_status.state=G2_DMA_STATE_RUNNING;dma_status.sequence++;return 0;
}
static unsigned g2_read_16(unsigned a) {
    if(a==RT_INTRMASK) return nic_mask;
    if(a==RT_INTRSTATUS&&during_status) { void (*f)(void)=during_status;during_status=NULL;f(); }
    return a==RT_INTRSTATUS?irq_status:a==RT_MII_BMSR?link_status:0;
}
#define RT_CMD_RESET 16
static bool fenced, reset_timeout, stuck_cmd, irq_busy, release_busy;
static unsigned g2_read_8(unsigned a) { (void)a;return fenced && !stuck_cmd ? 0 : RT_CMD_RX_ENABLE; }
static void g2_write_16(unsigned a,unsigned v) {
    ++writes;
    if(a==RT_MII_BMCR) ++phy_writes;
    if(a==RT_INTRSTATUS) ++irq_acks;
    if(a==RT_INTRMASK) { nic_mask=v; ++mask_writes; }
}
static void g2_write_8(unsigned a,unsigned v) { (void)a;(void)v;++writes; }
static unsigned tx_index(unsigned addr) {
    CHECK((mask || in_irq) && addr >= RT_TXSTATUS0 && addr < RT_TXSTATUS0 + 16 && !(addr & 3));
    return (addr - RT_TXSTATUS0) / 4;
}
static unsigned g2_read_32(unsigned a) { return tsd[tx_index(a)]; }
static void g2_write_32(unsigned a,unsigned v) {
    ++writes;
    if(a == RT_TXCONFIG) {
        CHECK((mask || in_irq) && v == 0x03000601);
        ++retries;
    }
    else if(a != RT_RXCONFIG) {
        unsigned idx = tx_index(a);
        CHECK((tsd[idx] & RT_TX_HOST_OWNS) && idx == rtl.cur_tx);
        tsd[idx] = v;
        ++starts;
    }
}
static void bba_tx_pio(const uint8_t *p, uintptr_t dest, size_t len) {
    CHECK(p && dest == txdesc[rtl.cur_tx] && len <= TX_BUFFER_LEN);
    ++copies;
    if(during_copy) during_copy();
}
static bool bba_tx_dma(const uint8_t *p, int n) {
    bba_tx_pio(p, txdesc[rtl.cur_tx], n);
    return true;
}
static void g2_memset_8(unsigned a, int v, size_t n) {
    CHECK(a + n == txdesc[rtl.cur_tx] + 60 && !v);
}
static void dbglog(int level,const char *s,...) { CHECK(!in_irq); (void)level;(void)s; }
static void bba_rx_inner(void) { CHECK(mask&&rx_users);++rx_calls; }
static int bba_hw_init(void) { ++hw_calls;bba_hw_retained=true;gaps_owner=1;return hw_init_fail?-1:0; }
static int gaps_network_retire(int owner) {
    CHECK(owner && bba_lifecycle_busy && !rx_worker && !dma_used && !tx_users);
    if(!fenced) { errno=EBUSY; return -1; }
    return 0;
}
static int rtl_reset(void) { CHECK(!nic_mask);++hw_calls;return reset_timeout?-1:0; }
static int asic_evt_release(int claim) { CHECK(claim);return irq_busy?-1:0; }
static int bba_release_sram(void) {
    CHECK(!bba_hw_retained && !bba_irq_claim);
    if(release_busy) return -1;
    gaps_owner=0;
    return 0;
}
static int bba_rxbuf_alloc(void) { return alloc_fail?-1:0; }
static void bba_rxbuf_free(void) { ++freed; }
static void set_ipv6_lladdr(void) { }
static bool tx_busy;
static int sem_trywait(int *s) { (void)s;return tx_busy ? -1 : 0; }
static int sem_wait_irqsafe(int *s) { (void)s;return 0; }
static void sem_signal(int *s) { (void)s; }
static int sem_init(int *s,int n) { (void)s;CHECK(n==1);++sem_inits;return 0; }
static void sem_destroy(int *s) { (void)s;++sem_destroys; }
static void bba_if_netinput(uint8_t *p,int n) { (void)p;(void)n; }
static void bba_set_rx_callback(void (*cb)(uint8_t *,int)) { eth_rx_callback=cb; }
static void bba_get_mac(uint8_t *p) { memcpy(p,rtl.mac,6); }
static int bba_if_detect(netif_t *d) { (void)d;return detect_fail?-1:0; }
int bba_shutdown_preflight(void);
static void bba_set_ispcfg(void) {
    if(registration_race) CHECK(bba_shutdown_preflight()<0&&bba_lifecycle_busy);
}
static int net_reg_device(netif_t *d) { ++registrations;if(closing)return -1;d->flags|=NETIF_REGISTERED;return 0; }
static int bba_if_tx(netif_t *d,const uint8_t *p,int n,int w) { (void)d;(void)p;(void)n;(void)w;return 0; }
static int bba_if_tx_commit(netif_t *d) { (void)d;return 0; }
static int bba_if_set_flags(netif_t *d,uint32_t a,uint32_t o) { (void)d;(void)a;(void)o;return 0; }
static int bba_if_set_mc(netif_t *d,const uint8_t *p,int n) { (void)d;(void)p;(void)n;return 0; }
int bba_shutdown_preflight(void);
#include "driver.inc"

static _Alignas(32) uint8_t packet[TX_BUFFER_LEN];
static kthread_t other_thread={.state=STATE_RUNNING};
static void input(uint8_t *p,int n) { CHECK(p==packet&&n==12);++delivered; }
static void reset(void) {
    memset(&rtl, 0, sizeof(rtl));
    for(unsigned i = 0; i < 4; ++i) tsd[i] = RT_TX_HOST_OWNS;
    starts = retries = copies = poll_timeout = 0;
    rx_overflow_pending = false;
    ext_reads = ext_held = mask_writes = 0;
    fenced=reset_timeout=stuck_cmd=irq_busy=release_busy=false;
    nic_mask = 0xc07f;
    during_copy = NULL;
    mask=0;in_irq=false;current=&main_thread;bba_if.flags=NETIF_INITIALIZED|NETIF_RUNNING;
    bba_hw_retained=true;bba_global_closing=bba_lifecycle_busy=false;bba_stage=BBA_RUNNING;
    tx_stats=(bba_tx_status_t){0};tx_copy_len=0;async_available=false;tx_done=NULL;
    tx_users=rx_users=0;input_owner=NULL;dma_seen=dma_known=false;dma_sequence=0;
    bba_stopping=false;dma_used=0;next_len=0;next_dst=next_src=packet;
    bba_irq_claim=gaps_owner=1;link_stable=true;rxin=1;rxout=0;rx_size=12;
    rx_pkt[0].rxbuff=packet;rx_pkt[0].offt=0;rx_pkt[0].pkt_size=12;
    worker=(kthread_worker_t){&worker_thread,true};rx_worker=&worker;
    eth_rx_callback=input;closing=status_fail=create_fail=poll_fail=hw_init_fail=alloc_fail=false;
    destroys=wakes=writes=chains=rx_calls=hw_calls=freed=delivered=0;
    dma_status=(g2_dma_status_t){.state=G2_DMA_STATE_IDLE};during_join=after_worker_free=NULL;
    irq_status=phy_writes=irq_acks=0;during_status=NULL;link_status=RT_MII_LINK;
    tx_sema_initialized=detect_fail=registration_race=false;sem_inits=sem_destroys=registrations=0;
}
/* Exercise the real retirement boundary with a connected UDP stand-in. */
#define MSG_DONTWAIT 1
typedef struct { char id[4]; uint32_t address, size; } command_t;
static bool initted, retiring;
static unsigned users, notices;
static int dcls_socket = 7;
static netif_t *console_if, *net_default_dev;
static void dcload_syscall_set(void *fn) { CHECK(!fn && retiring && !users); }
static void dcload_syscall_net_shutdown(void) { CHECK(initted); initted=false; }
static size_t send(int fd, const void *buf, size_t len, int flags) {
    CHECK(fd==7 && flags==MSG_DONTWAIT && len==12 && !memcmp(buf,"DC00",4));
    CHECK(!memcmp((const char *)buf+4,"\0\0\0\0\0\0\0\0",8));
    CHECK(bba_lifecycle_busy && !bba_stopping && gaps_owner && !mask);
    ++notices;
    return len;
}
#define dcload_net_retire loader_stop
#include "loader.inc"
#undef dcload_net_retire
static void expect_busy(void) { CHECK(bba_if_stop(&bba_if)==-1);CHECK(destroys==0&&rx_worker==&worker&&worker.live);CHECK(bba_stopping); }
static void poll_self(uint8_t *p,int n) {
    input(p,n); CHECK(bba_if_stop(&bba_if)==-1&&errno==EDEADLK);CHECK(!bba_stopping);
    CHECK(!bba_rx_process()); /* Recursive poll cannot borrow the same queue item. */
}
static void close_during_delivery(uint8_t *p,int n) {
    input(p,n);current=&other_thread;expect_busy();current=&main_thread;
}
static void close_during_poll(void) {
    CHECK(rx_users==1&&!mask);current=&other_thread;expect_busy();
    CHECK(bba_if_start(&bba_if)<0);current=&main_thread;
}
static void concurrent_stop_after_free(void) {
    CHECK(bba_shutdown_context_check()<0&&errno==EBUSY);
    CHECK(bba_if_stop(&bba_if)<0&&errno==EBUSY);
}
static void worker_returns(void) { CHECK(input_owner==&worker_thread);input_owner=NULL; }
static void tx_irq(unsigned status) {
    in_irq = true;
    irq_status = status;
    bba_irq_hnd(0, NULL);
    in_irq = false;
}
static void lose_link(void) { link_stable = false; }
static void test_tx(void) {
    const unsigned done = RT_TX_HOST_OWNS | RT_TX_STATUS_OK;
    reset();
    for(unsigned i = 0; i < 4; ++i)
        CHECK(bba_tx(packet, 64, BBA_TX_NOWAIT) == BBA_TX_OK);
    CHECK(rtl.tx_pending == 4 && rtl.cur_tx == 0);
    tsd[0] |= RT_TX_HOST_OWNS;
    tsd[1] |= done;
    tx_irq(RT_INT_TX_OK);
    CHECK(bba_tx(packet, 64, BBA_TX_NOWAIT) == BBA_TX_AGAIN);
    CHECK(bba_tx(packet, 64, BBA_TX_WAIT) == BBA_TX_ERROR && errno == ETIMEDOUT);
    CHECK(poll_timeout == 5000 && copies == 4 && starts == 4 && rtl.tx_pending == 4);
    tsd[0] |= RT_TX_STATUS_OK; /* Late completion, interrupt lost. */
    CHECK(bba_tx(packet, 63, BBA_TX_NOWAIT) == BBA_TX_OK);
    CHECK(rtl.tx_pending == 3 && rtl.cur_tx == 1 && tsd[0] == 63);
    tsd[2] |= RT_TX_ABORTED;
    tx_irq(RT_INT_TX_ERR);
    tx_irq(RT_INT_TX_ERR);
    CHECK(bba_tx(packet, 64, BBA_TX_NOWAIT) == BBA_TX_AGAIN);
    CHECK(retries == 1 && starts == 5 && tsd[2] == (RT_TX_ABORTED | 64));
    tsd[2] |= done;
    tsd[3] |= RT_TX_UNDERRUN | RT_TX_HOST_OWNS;
    tsd[0] |= done;
    tx_irq(RT_INT_TX_OK);
    CHECK(!rtl.tx_pending && !rtl.tx_retried && rtl.tx_threshold == 2);
    for(unsigned i = 0; i < 32; ++i) {
        unsigned slot = rtl.cur_tx;
        CHECK(bba_tx(packet, 12, BBA_TX_NOWAIT) == BBA_TX_OK);
        CHECK(tsd[slot] == ((rtl.tx_threshold << 16) | 60u));
        tsd[slot] |= RT_TX_UNDERRUN | RT_TX_HOST_OWNS;
        tx_irq(RT_INT_TX_ERR);
    }
    CHECK(rtl.tx_threshold == 48 && !rtl.tx_pending && retries == 1);

    reset();
    CHECK(bba_tx(packet, 1793, BBA_TX_NOWAIT) == BBA_TX_OK);
    CHECK(bba_tx(packet, 64, BBA_TX_NOWAIT) == BBA_TX_AGAIN);
    tsd[0] |= RT_TX_HOST_OWNS;
    CHECK(bba_tx(packet, 64, BBA_TX_NOWAIT) == BBA_TX_OK);
    CHECK(bba_if_stop(&bba_if) == 0);
    tsd[0] |= RT_TX_ABORTED;
    tx_irq(RT_INT_TX_ERR);
    CHECK(!retries && rtl.tx_pending == 2 && gaps_owner == 1);
    CHECK(bba_if_start(&bba_if) == 0);
    CHECK(bba_tx(packet, 64, BBA_TX_NOWAIT) == BBA_TX_AGAIN && retries == 1);
    tsd[0] = tsd[1] = done;
    CHECK(bba_tx(packet, 64, BBA_TX_NOWAIT) == BBA_TX_OK && rtl.tx_pending == 1);

    reset();
    during_copy = lose_link;
    CHECK(bba_tx(packet, 64, BBA_TX_NOWAIT) == BBA_TX_ERROR && !starts);
    CHECK(bba_tx(packet, 64, BBA_TX_NOWAIT) == BBA_TX_AGAIN);
    CHECK(bba_tx(packet, 64, BBA_TX_WAIT) == BBA_TX_ERROR && errno == ETIMEDOUT);
    reset();
    during_copy = expect_busy;
    CHECK(bba_tx(packet, 256, BBA_TX_WAIT) == BBA_TX_ERROR);
    CHECK(!starts && !rtl.tx_pending && !tx_users && !mask);
    puts("driver: TX wrap, lost IRQ, abort, underrun, timeout and stop passed");
}
int main(void) {
    test_tx();
    for(int loss=0;loss<3;loss++) {
        reset();
        async_available=true;
        memset(packet,0x55,sizeof(packet));
        CHECK(!bba_tx(packet+1,257,BBA_TX_NOWAIT));
        memset(packet,0,sizeof(packet));
        CHECK(!starts&&dma_used&&tx_done&&dma_bytes==288);
        CHECK(dma_src[0]==0x55&&dma_src[256]==0x55&&!dma_src[257]);
        CHECK(bba_tx(packet,64,BBA_TX_NOWAIT)==BBA_TX_AGAIN);
        bba_tx_status_t status;
        CHECK(!bba_get_tx_status(&status)&&status.copying&&status.async_copies==1);
        if(loss==1) {
            link_status=0;bba_link_change();
            link_status=RT_MII_LINK;bba_link_change();
        }
        if(loss==2) CHECK(bba_if_stop(&bba_if)<0&&errno==EBUSY);
        dma_status.state=G2_DMA_STATE_COMPLETE;
        tx_done(NULL);
        CHECK(!dma_used&&!tx_copy_len&&starts==(loss==0));
        CHECK(!bba_get_tx_status(&status)&&status.discarded==(loss!=0));
        if(!loss) CHECK((tsd[0]&8191)==257&&status.pending==1&&status.submitted==1);
    }
    puts("driver: asynchronous TX ownership, link generation and stop passed");
    reset();
    dma_used = 1;
    rxin = rxout;
    irq_status = RT_INT_RX_OK;
    CHECK(bba_if_rx_poll(&bba_if) == 0 && !rx_calls && dma_used);
    tx_irq(RT_INT_RXBUF_OVERFLOW);
    CHECK(rx_overflow_pending && !(nic_mask & RT_INT_RXBUF_OVERFLOW));
    CHECK(irq_acks == 1 && !rx_calls && !wakes && dma_used);
    bba_dma_cb(NULL);
    CHECK(!dma_used && !rx_overflow_pending && !wakes && !rx_calls);
    CHECK(irq_acks == 2 && nic_mask == 0xc07f);
    reset();
    dma_used = 1;
    tx_irq(RT_INT_RXBUF_OVERFLOW);
    expect_busy();
    bba_dma_cb(NULL);
    CHECK(rx_overflow_pending && !irq_acks);
    CHECK(bba_if_stop(&bba_if) == 0 && bba_if_start(&bba_if) == 0);
    CHECK(!rx_overflow_pending && nic_mask == 0xc07f);
    reset();
    tx_irq(RT_INT_LINK_CHANGE);
    CHECK(ext_reads == 3 && !mask_writes && link_stable);
    reset();
    ext_held = 1;
    link_status = 0;
    tx_irq(RT_INT_LINK_CHANGE);
    CHECK(ext_reads == 4 && !mask_writes && !link_stable);
    reset();
    ext_held = 20;
    tx_irq(RT_INT_TX_OK);
    CHECK(ext_reads == 5 && mask_writes == 2 && nic_mask == 0xc07f);
    reset();fenced=true;dcload_net_retire=loader_stop;
    console_if=net_default_dev=&bba_if;initted=true;users=1;
    CHECK(bba_shutdown_preflight()<0 && errno==EBUSY && !bba_stopping && gaps_owner);
    CHECK(retiring && initted && !notices);
    users=0;
    CHECK(!bba_shutdown_preflight() && notices==1 && !initted && !gaps_owner);
    CHECK(!bba_shutdown_preflight() && notices==1);
    reset();fenced=true;initted=true;retiring=false;net_default_dev=NULL;
    CHECK(!bba_shutdown_preflight() && notices==1 && !initted);
    dcload_net_retire=NULL;
    reset();dma_used=1;next_len=64;dma_seen=dma_known=true;dma_sequence=3;
    dma_status=(g2_dma_status_t){G2_DMA_STATE_RUNNING,0,true,3};expect_busy();
    bba_dma_cb(NULL);CHECK(!next_len&&!dma_used&&!wakes&&!chains&&!rx_calls);
    dma_status.state=G2_DMA_STATE_COMPLETE;expect_busy(); /* callback still pending */
    dma_status.callback_pending=false;CHECK(bba_if_stop(&bba_if)==0&&destroys==1&&rx_worker==NULL);
    CHECK(bba_hw_retained&&gaps_owner==1&&!writes);CHECK(bba_if_start(&bba_if)==0&&!bba_stopping);
    reset();after_worker_free=concurrent_stop_after_free;CHECK(bba_if_stop(&bba_if)==0);
    reset();bba_stopping=true;rx_finish_enq(1);rx_reset();CHECK(!wakes&&!writes);
    reset();tx_users=1;expect_busy();CHECK(!writes);reset();rx_users=1;expect_busy();
    reset();status_fail=true;expect_busy();CHECK(errno==ENODEV);
    reset();dma_seen=true;dma_known=false;expect_busy();
    reset();dma_seen=dma_known=true;dma_sequence=9;dma_status=(g2_dma_status_t){G2_DMA_STATE_COMPLETE,0,false,8};expect_busy();
    dma_status.sequence=9;dma_status.state=G2_DMA_STATE_CANCELLED;expect_busy();
    dma_status.state=G2_DMA_STATE_COMPLETE;dma_status.result=EIO;expect_busy();
    reset();bba_lifecycle_busy=true;CHECK(bba_if_stop(&bba_if)<0&&!bba_stopping&&!destroys);
    reset();in_irq=true;CHECK(bba_if_stop(&bba_if)<0&&!bba_stopping);in_irq=false;mask=0xf0;CHECK(bba_if_stop(&bba_if)<0&&!bba_stopping);
    reset();current=&worker_thread;CHECK(bba_if_stop(&bba_if)<0&&errno==EDEADLK&&!bba_stopping);
    reset();eth_rx_callback=poll_self;CHECK(bba_rx_process()&&delivered==1&&!input_owner&&rxout==1);
    reset();eth_rx_callback=close_during_delivery;CHECK(bba_rx_process()&&delivered==1&&!input_owner);CHECK(bba_if_stop(&bba_if)==0);
    reset();input_owner=&worker_thread;during_join=worker_returns;CHECK(bba_if_stop(&bba_if)==0&&!input_owner);
    reset();CHECK(bba_shutdown_preflight()<0&&errno==EBUSY&&bba_global_closing);CHECK(!writes&&!freed&&!hw_calls);
    CHECK(bba_if_shutdown(&bba_if)<0&&!hw_calls&&!freed);CHECK(bba_if_start(&bba_if)<0);
    reset();bba_if.flags=0;rx_worker=NULL;CHECK(bba_shutdown_preflight()<0&&gaps_owner==1&&!hw_calls);
    fenced=reset_timeout=true;
    CHECK(bba_shutdown_preflight()<0 && errno==ETIMEDOUT && gaps_owner && bba_irq_claim);
    reset_timeout=false;stuck_cmd=true;
    CHECK(bba_shutdown_preflight()<0 && errno==EIO && gaps_owner && bba_irq_claim);
    stuck_cmd=false;irq_busy=true;
    CHECK(bba_shutdown_preflight()<0 && gaps_owner && bba_irq_claim);
    irq_busy=false;release_busy=true;
    CHECK(bba_shutdown_preflight()<0 && gaps_owner && !bba_irq_claim);
    release_busy=false;
    unsigned attempts=hw_calls;
    CHECK(!bba_shutdown_preflight() && !gaps_owner && hw_calls==attempts);
    reset();fenced=true;CHECK(!bba_if_shutdown(&bba_if) && !gaps_owner && freed==1);
    CHECK(!bba_if_shutdown(&bba_if) && freed==1);
    reset();bba_hw_retained=false;gaps_owner=0;rx_worker=NULL;bba_if.flags=0;CHECK(bba_shutdown_preflight()==0);
    reset();CHECK(bba_if_stop(&bba_if)==0);create_fail=true;CHECK(bba_if_start(&bba_if)<0&&bba_stopping&&!rx_worker);create_fail=false;CHECK(bba_if_start(&bba_if)==0);
    reset();CHECK(bba_if_stop(&bba_if)==0);poll_fail=true;CHECK(bba_if_start(&bba_if)<0&&bba_stopping&&!rx_worker);
    reset();bba_if.flags=0;rx_worker=NULL;alloc_fail=true;CHECK(bba_if_init(&bba_if)<0&&bba_hw_retained&&!bba_lifecycle_busy&&!freed);
    reset();
    CHECK(bba_tx(packet, -1, 0)==BBA_TX_ERROR && tx_users==0);
    CHECK(bba_tx(packet, TX_BUFFER_LEN+1, 0)==BBA_TX_ERROR && tx_users==0);
    tx_busy=true;
    CHECK(bba_tx(packet,12,0)==BBA_TX_AGAIN && tx_users==0);
    CHECK(bba_tx(packet,12,1)==0 && tx_users==0);
    tx_busy=false;
    reset();bba_stopping=true;CHECK(bba_tx(packet,12,0)==BBA_TX_ERROR&&tx_users==0);
    reset();current=&worker_thread;bba_rx_worker(NULL);CHECK(delivered==1&&rxout==rxin);
    reset();CHECK(bba_init()<0&&rx_worker==&worker&&!sem_inits); /* live registration retained */
    reset();bba_hw_retained=false;gaps_owner=0;rx_worker=NULL;bba_if.flags=0;
    detect_fail=true;CHECK(bba_init()<0&&sem_inits==1&&!bba_lifecycle_busy);
    detect_fail=false;CHECK(bba_init()==0&&sem_inits==1&&registrations==1);
    CHECK(bba_init()==0&&registrations==1);CHECK(bba_shutdown()==0&&sem_destroys==1);
    CHECK(bba_shutdown()==0&&sem_destroys==1);CHECK(bba_init()<0&&sem_inits==1);
    reset();bba_hw_retained=false;gaps_owner=0;rx_worker=NULL;bba_if.flags=0;
    registration_race=true;CHECK(bba_init()==0&&!bba_global_closing);CHECK(bba_init()==0&&registrations==1);
    reset();during_status=close_during_poll;irq_status=RT_INT_RX_OK;
    CHECK(bba_if_rx_poll(&bba_if)==0&&rx_users==0&&!delivered&&irq_acks==1&&!destroys);
    CHECK(bba_if_stop(&bba_if)==0);CHECK(bba_if_start(&bba_if)==0);
    reset();eth_rx_callback=close_during_delivery;irq_status=RT_INT_RX_OK;
    CHECK(bba_if_rx_poll(&bba_if)==0&&rx_users==0&&delivered==1);CHECK(bba_if_stop(&bba_if)==0);
    reset();bba_stopping=true;irq_status=RT_INT_RX_OK;CHECK(bba_if_rx_poll(&bba_if)==0&&!writes&&!rx_calls&&!delivered);
    for(unsigned mode=0;mode<5;++mode) {
        reset();link_status=0;irq_status=RT_INT_LINK_CHANGE|RT_INT_RX_OK;
        if(mode==0){bba_stage=BBA_STOPPING;bba_stopping=true;}
        if(mode==1){CHECK(bba_if_stop(&bba_if)==0);}
        if(mode==2){closing=true;}
        if(mode==3){bba_global_closing=true;bba_stage=BBA_STARTING;}
        if(mode==4){tx_users=1;expect_busy();}
        bba_irq_hnd(0,NULL);CHECK(!phy_writes&&irq_acks==2);
    }
    reset();bba_stage=BBA_STARTING;bba_stopping=true;link_status=0;irq_status=RT_INT_LINK_CHANGE;
    bba_irq_hnd(0,NULL);CHECK(phy_writes==1&&!link_stable&&irq_acks==1);
    link_status=RT_MII_LINK;bba_irq_hnd(0,NULL);CHECK(phy_writes==1&&link_stable);
    reset();link_status=0;irq_status=RT_INT_LINK_CHANGE;bba_irq_hnd(0,NULL);CHECK(phy_writes==1&&!link_stable);
    reset();CHECK(bba_if_stop(&bba_if)==0);link_status=0; /* stale prior link must not reopen */
    CHECK(bba_if_start(&bba_if)<0&&bba_stopping&&phy_writes==1&&!link_stable);
    puts("driver: retirement, callback, poll, startup and retained-resource cases passed");
}
