/* Dreamcast target test. No Ethernet interface. A simulated serial peer
   splits frames across reads and checks the byte stream in both directions. */
#include <kos.h>
#include <ppp/ppp.h>
#include <arpa/inet.h>
#include <poll.h>
#include <unistd.h>

KOS_INIT_FLAGS(INIT_DEFAULT);
#define CHECK(x) do { if(!(x)) { printf("FAIL line %d\n", __LINE__); return 1; } } while(0)

static uint8_t in[512], out[192];
static size_t first, last, used;
static bool escaped, bad;
static unsigned stopped;

static uint16_t update(uint16_t crc, uint8_t c) {
    crc ^= c;
    for(int i = 0; i < 8; ++i)
        crc = (crc >> 1) ^ ((crc & 1) ? 0x8408 : 0);
    return crc;
}

static void encode(uint8_t c) {
    if(c < 32 || c == 0x7d || c == 0x7e) {
        in[last++] = 0x7d;
        c ^= 32;
    }
    in[last++] = c;
}

static void send_frame(const uint8_t *frame, size_t len) {
    uint16_t crc = 0xffff;
    if(last + 2 * len + 6 > sizeof(in)) {
        bad = true;
        return;
    }
    in[last++] = 0x7e;
    for(size_t i = 0; i < len; ++i) {
        crc = update(crc, frame[i]);
        encode(frame[i]);
    }
    crc ^= 0xffff;
    encode(crc);
    encode(crc >> 8);
    in[last++] = 0x7e;
}

static void respond(void) {
    static const uint8_t lcp[] = {255,3,0xc0,0x21,1,3,0,8,1,4,4,0};
    static const uint8_t ipcp[] = {255,3,0x80,0x21,1,4,0,10,3,6,10,0,0,1};
    uint16_t crc = 0xffff;
    for(size_t i = 0; i < used; ++i)
        crc = update(crc, out[i]);
    if(crc != 0xf0b8 || used < 10 || out[0] != 255 || out[1] != 3) {
        bad = true;
        return;
    }
    if(out[2] == 0 && out[3] == 0x21 && used >= 34) {
        uint8_t addr[4];
        memcpy(addr, out + 16, 4);
        memcpy(out + 16, out + 20, 4);
        memcpy(out + 20, addr, 4);
        send_frame(out, used - 2);
    }
    else if(out[4] == 1 && out[2] == 0xc0) {
        out[4] = 2;
        send_frame(out, used - 2);
        send_frame(lcp, sizeof(lcp));
    }
    else if(out[4] == 1 && out[2] == 0x80 && used == 22) {
        if(!out[10]) {
            out[4] = 3;
            memcpy(out + 10, (uint8_t[]){10,0,0,2}, 4);
            memcpy(out + 16, (uint8_t[]){10,0,0,1}, 4);
            send_frame(out, used - 2);
        }
        else {
            out[4] = 2;
            send_frame(out, used - 2);
            send_frame(ipcp, sizeof(ipcp));
        }
    }
}

static int tx(ppp_device_t *d, const uint8_t *p, size_t len, uint32_t flags) {
    (void)d;
    (void)flags;
    for(size_t i = 0; i < len; ++i) {
        if(p[i] == 0x7e) {
            if(used)
                respond();
            used = 0;
            escaped = false;
        }
        else if(p[i] == 0x7d)
            escaped = true;
        else {
            if(used == sizeof(out))
                return -1;
            out[used++] = p[i] ^ (escaped ? 32 : 0);
            escaped = false;
        }
    }
    return bad ? -1 : 0;
}

static const uint8_t *rx(ppp_device_t *d, ssize_t *len) {
    (void)d;
    if(first == last) {
        first = last = 0;
        *len = 0;
        return NULL;
    }
    *len = 1;
    return &in[first++];
}

static int up(ppp_device_t *d) { (void)d; return 0; }
static int down(ppp_device_t *d) { (void)d; ++stopped; return 0; }

int main(void) {
    static ppp_device_t dev = { .detect = up, .init = up, .shutdown = down,
                                .tx = tx, .rx = rx };
    CHECK(!net_default_dev);
    /* Aborted input must not leak an escape into the first real frame. */
    in[last++] = 0x7e;
    in[last++] = 0x7d;
    in[last++] = 0x7e;
    CHECK(!ppp_init() && !ppp_set_device(&dev));
    CHECK(!ppp_connect_timed(5000) && !bad);
    CHECK(net_default_dev && (net_default_dev->flags & NETIF_NOETH));
    CHECK(net_default_dev->mtu == 1024);
    int s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    struct sockaddr_in to = { .sin_family = AF_INET, .sin_port = htons(2300) };
    CHECK(s >= 0 && !bind(s, (struct sockaddr *)&to, sizeof(to)));
    to.sin_addr.s_addr = htonl(0x0a000001);
    uint8_t data[] = {0,1,3,0x7d,0x7e,0xff}, echo[sizeof(data)];
    CHECK(sendto(s, data, sizeof(data), 0, (struct sockaddr *)&to, sizeof(to)) == sizeof(data));
    struct pollfd fd = { .fd = s, .events = POLLIN };
    CHECK(poll(&fd, 1, 2000) == 1);
    CHECK(recv(s, echo, sizeof(echo), MSG_DONTWAIT) == sizeof(echo));
    CHECK(!bad && !memcmp(data, echo, sizeof(data)));
    close(s);
    net_shutdown();
    CHECK(stopped == 1 && !net_default_dev);
    printf("RESULT: PASS (serial PPP, framing, UDP, active shutdown)\n");
    return 0;
}
