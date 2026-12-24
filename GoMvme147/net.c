//
//  net.c
//  Mvme147
//
//  Created by Olivier De Smet on 22/11/2026. & Claude
//
//  Host network engine for the LANCE: libslirp (macOS / Linux).
//
//  Model: everything runs in the emulation thread (libslirp is not
//  reentrant). Lance_DoTimers calls Net_Poll ~ every emulated ms
//  (zero-timeout poll() on the slirp sockets) and Net_RxPump to hand
//  pending frames to the LANCE as soon as its receiver is free.
//
//  Build: -I/usr/local/include  -L/usr/local/lib -lslirp
//

#include <string.h>
#include <time.h>
#include <sys/time.h>

#include "system.h"
#include "snapshot.h"
#include "net.h"

// NET_OFF is set in build_options.h (directly or through TRACE_MODE).

#include <ctype.h>
#include <strings.h>
#include <arpa/inet.h>

// #define DEBUG_NET

static NET_CONFIG netRun;                   // settings the running engine was started with
static bool netStarted;

//################
//#
//#    Receive queue (wire -> LANCE)
//#
//################

#define RXQ_SIZE    128             // frames
#define FRAME_MAX   1514

typedef struct {
    WORD    len;
    BYTE    data[FRAME_MAX];
} NET_FRAME;

static NET_FRAME rxq[RXQ_SIZE];
static int rxq_head = 0;            // next frame to deliver
static int rxq_count = 0;
static DWORD rxq_drops = 0;

static void rxq_push(const BYTE *buf, int len) {
    if (len <= 0) return;
    if (len > FRAME_MAX) len = FRAME_MAX;
    if (rxq_count == RXQ_SIZE) {
        rxq_drops++;
#ifdef DEBUG_NET
        fprintf(stderr, "NET rx queue full, frame dropped (%u)\n", rxq_drops);
#endif
        return;
    }
    NET_FRAME *f = &rxq[(rxq_head + rxq_count) % RXQ_SIZE];
    memcpy(f->data, buf, len);
    f->len = (WORD)len;
    rxq_count++;
}

//################
//#
//#    Capture pcap
//#
//################

#ifdef NET_PCAP_FILE
static FILE *pcap_fd = NULL;

static void pcap_open(void) {
    char xpath[1024];
    pcap_fd = fopen(expandPathOr(NET_PCAP_FILE, xpath), "wb");
    if (pcap_fd == NULL) {
        fprintf(stderr, "NET cannot create %s\n", NET_PCAP_FILE);
        return;
    }
    DWORD hdr[6] = { 0xa1b2c3d4, 0x00040002, 0, 0, 65535, 1 };   // v2.4, Ethernet
    fwrite(hdr, sizeof(hdr), 1, pcap_fd);
    fflush(pcap_fd);
}

static void pcap_write(const BYTE *buf, int len) {
    if (pcap_fd == NULL) return;
    struct timeval tv;
    gettimeofday(&tv, NULL);
    DWORD rec[4] = { (DWORD)tv.tv_sec, (DWORD)tv.tv_usec, (DWORD)len, (DWORD)len };
    fwrite(rec, sizeof(rec), 1, pcap_fd);
    fwrite(buf, len, 1, pcap_fd);
    fflush(pcap_fd);
}
#else
#define pcap_open()
#define pcap_write(b, l)
#endif

//################
//#
//#    libslirp
//#
//################

#ifdef NET_USE_SLIRP

#include <poll.h>
#include <arpa/inet.h>
#include "slirp/libslirp.h"

#ifndef SLIRP_CHECK_VERSION
#define SLIRP_CHECK_VERSION(major, minor, micro) 0
#endif

// return type of the send_packet callback: slirp_ssize_t in recent libslirp (4.9.x, macOS),
// ssize_t before (4.7.0 on Debian); both are ssize_t on macOS and Linux
#if SLIRP_CHECK_VERSION(4, 9, 0)
typedef slirp_ssize_t net_ssize_t;
#else
typedef ssize_t net_ssize_t;
#endif

static Slirp *slirp = NULL;

// --- clock and timeouts (ms) ---

static int64_t clock_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000000LL + ts.tv_nsec;
}

#define NET_TIMERS 16
typedef struct {
    bool        used;
    bool        armed;
    SlirpTimerCb cb;
    void        *cb_opaque;
    int64_t     expire_ms;
} NET_TIMER;
static NET_TIMER timers[NET_TIMERS];

static void timers_run(void) {
    int64_t now_ms = clock_ns() / 1000000;
    for (int i = 0; i < NET_TIMERS; i++) {
        if (timers[i].used && timers[i].armed && (now_ms >= timers[i].expire_ms)) {
            timers[i].armed = false;
            timers[i].cb(timers[i].cb_opaque);
        }
    }
}

// --- callbacks ---

static net_ssize_t cb_send_packet(const void *buf, size_t len, void *opaque) {
    (void)opaque;
#ifdef DEBUG_NET
    fprintf(stderr, "NET slirp -> guest %zu bytes\n", len);
#endif
    pcap_write(buf, (int)len);
    rxq_push(buf, (int)len);
    return (net_ssize_t)len;
}

static void cb_guest_error(const char *msg, void *opaque) {
    (void)opaque;
    fprintf(stderr, "NET slirp guest error: %s\n", msg);
}

static int64_t cb_clock_get_ns(void *opaque) {
    (void)opaque;
    return clock_ns();
}

static void *cb_timer_new(SlirpTimerCb cb, void *cb_opaque, void *opaque) {
    (void)opaque;
    for (int i = 0; i < NET_TIMERS; i++) {
        if (!timers[i].used) {
            timers[i].used = true;
            timers[i].armed = false;
            timers[i].cb = cb;
            timers[i].cb_opaque = cb_opaque;
            return &timers[i];
        }
    }
    fprintf(stderr, "NET slirp: no more timers\n");
    return NULL;
}

static void cb_timer_free(void *timer, void *opaque) {
    (void)opaque;
    if (timer) ((NET_TIMER *)timer)->used = false;
}

static void cb_timer_mod(void *timer, int64_t expire_time, void *opaque) {
    (void)opaque;
    if (timer) {
        ((NET_TIMER *)timer)->expire_ms = expire_time;
        ((NET_TIMER *)timer)->armed = true;
    }
}

static void cb_register_poll_fd(int fd, void *opaque) { (void)fd; (void)opaque; }
static void cb_unregister_poll_fd(int fd, void *opaque) { (void)fd; (void)opaque; }
static void cb_notify(void *opaque) { (void)opaque; }

static const SlirpCb slirp_cb = {
    .send_packet        = cb_send_packet,
    .guest_error        = cb_guest_error,
    .clock_get_ns       = cb_clock_get_ns,
    .timer_new          = cb_timer_new,
    .timer_free         = cb_timer_free,
    .timer_mod          = cb_timer_mod,
    .register_poll_fd   = cb_register_poll_fd,
    .unregister_poll_fd = cb_unregister_poll_fd,
    .notify             = cb_notify,
};

// --- poll ---

#define NET_POLLFDS 256
static struct pollfd pollfds[NET_POLLFDS];
static int npollfds;

static int cb_add_poll(int fd, int events, void *opaque) {
    (void)opaque;
    if (npollfds >= NET_POLLFDS) return -1;
    short ev = 0;
    if (events & SLIRP_POLL_IN)  ev |= POLLIN;
    if (events & SLIRP_POLL_OUT) ev |= POLLOUT;
    if (events & SLIRP_POLL_PRI) ev |= POLLPRI;
    pollfds[npollfds].fd = fd;
    pollfds[npollfds].events = ev;
    pollfds[npollfds].revents = 0;
    return npollfds++;
}

static int cb_get_revents(int idx, void *opaque) {
    (void)opaque;
    if ((idx < 0) || (idx >= npollfds)) return 0;
    short re = pollfds[idx].revents;
    int ev = 0;
    if (re & POLLIN)   ev |= SLIRP_POLL_IN;
    if (re & POLLOUT)  ev |= SLIRP_POLL_OUT;
    if (re & POLLPRI)  ev |= SLIRP_POLL_PRI;
    if (re & POLLERR)  ev |= SLIRP_POLL_ERR;
    if (re & POLLHUP)  ev |= SLIRP_POLL_HUP;
    if (re & POLLNVAL) ev |= SLIRP_POLL_ERR;
    return ev;
}

#if SLIRP_CHECK_VERSION(4, 9, 0)
static int cb_add_poll_socket(slirp_os_socket fd, int events, void *opaque) {
    return cb_add_poll((int)fd, events, opaque);
}
#endif

static void slirp_poll(void) {
    uint32_t timeout = 0;
    npollfds = 0;
#if SLIRP_CHECK_VERSION(4, 9, 0)
    slirp_pollfds_fill_socket(slirp, &timeout, cb_add_poll_socket, NULL);
#else
    slirp_pollfds_fill(slirp, &timeout, cb_add_poll, NULL);
#endif
    int ret = 0;
    if (npollfds > 0) {
        ret = poll(pollfds, (nfds_t)npollfds, 0);
    }
    slirp_pollfds_poll(slirp, (ret < 0), cb_get_revents, NULL);
    timers_run();
}

// --- port forwarding ---

static void add_forwards(int is_udp, const NET_FWD *fwd, int n) {
    struct in_addr host_addr, guest_addr;
#ifdef NET_HOSTFWD_LOCALHOST_ONLY
    inet_pton(AF_INET, "127.0.0.1", &host_addr);
#else
    host_addr.s_addr = htonl(INADDR_ANY);
#endif
    inet_pton(AF_INET, NET_SLIRP_DHCP, &guest_addr);
    for (int i = 0; i < n; i++) {
        if (slirp_add_hostfwd(slirp, is_udp, host_addr, fwd[i].host, guest_addr, fwd[i].guest) < 0) {
            fprintf(stderr, "NET slirp: cannot forward %s host:%d -> guest:%d\n",
                    is_udp ? "udp" : "tcp", fwd[i].host, fwd[i].guest);
        } else {
            fprintf(stderr, "NET slirp: forward %s host:%d -> guest %s:%d\n",
                    is_udp ? "udp" : "tcp", fwd[i].host, NET_SLIRP_DHCP, fwd[i].guest);
        }
    }
}

static bool slirp_start(void) {
    SlirpConfig cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.version = 4;
    cfg.restricted = 0;
    cfg.in_enabled = true;
    inet_pton(AF_INET, NET_SLIRP_NETWORK, &cfg.vnetwork);
    inet_pton(AF_INET, NET_SLIRP_NETMASK, &cfg.vnetmask);
    inet_pton(AF_INET, NET_SLIRP_HOST, &cfg.vhost);
    inet_pton(AF_INET, NET_SLIRP_DHCP, &cfg.vdhcp_start);
    inet_pton(AF_INET, NET_SLIRP_DNS, &cfg.vnameserver);
#ifdef NET_SLIRP_IPV6
    cfg.in6_enabled = true;
    inet_pton(AF_INET6, "fec0::", &cfg.vprefix_addr6);
    cfg.vprefix_len = 64;
    inet_pton(AF_INET6, "fec0::2", &cfg.vhost6);
    inet_pton(AF_INET6, "fec0::3", &cfg.vnameserver6);
#else
    cfg.in6_enabled = false;
#endif
    cfg.vhostname = netRun.hostname;
#ifdef NET_SLIRP_TFTP_PATH
    cfg.tftp_path = NET_SLIRP_TFTP_PATH;
    cfg.tftp_server_name = NET_SLIRP_HOST;
#endif
#ifdef NET_SLIRP_BOOTFILE
    cfg.bootfile = NET_SLIRP_BOOTFILE;
#endif
    cfg.if_mtu = 1500;
    cfg.if_mru = 1500;
    cfg.disable_host_loopback = false;
#ifdef NET_SLIRP_EMU
    cfg.enable_emu = true;              // FTP PORT rewriting (and the other slirp emulations)
#else
    cfg.enable_emu = false;
#endif

    slirp = slirp_new(&cfg, &slirp_cb, NULL);
    if (slirp == NULL) {
        fprintf(stderr, "NET slirp_new failed\n");
        return false;
    }
    fprintf(stderr, "NET libslirp %s : net %s/%s gw %s dns %s dhcp %s hostname %s\n", slirp_version_string(),
            NET_SLIRP_NETWORK, NET_SLIRP_NETMASK, NET_SLIRP_HOST, NET_SLIRP_DNS, NET_SLIRP_DHCP, netRun.hostname);
    add_forwards(0, netRun.tcp, netRun.nTcp);
    add_forwards(1, netRun.udp, netRun.nUdp);
    return true;
}

#endif /* NET_USE_SLIRP */

//################
//#
//#    Configuration (NET_SLIRP_DHCP, NET_SLIRP_HOSTNAME, NET_HOSTFWD_TCP / _UDP lines)
//#
//################

NET_CONFIG NetCfg;

void Net_ConfigDefaults(void) {
    memset(&NetCfg, 0, sizeof(NetCfg));
    snprintf(NetCfg.hostname, sizeof(NetCfg.hostname), "%s", NET_SLIRP_HOSTNAME);
#ifdef NET_HOSTFWD_TCP
    {
        static const NET_FWD d[] = NET_HOSTFWD_TCP;
        for (int i = 0; (i < (int)(sizeof(d) / sizeof(d[0]))) && (i < NET_FWD_MAX); i++)
            NetCfg.tcp[NetCfg.nTcp++] = d[i];
    }
#endif
#ifdef NET_HOSTFWD_UDP
    {
        static const NET_FWD d[] = NET_HOSTFWD_UDP;
        for (int i = 0; (i < (int)(sizeof(d) / sizeof(d[0]))) && (i < NET_FWD_MAX); i++)
            NetCfg.udp[NetCfg.nUdp++] = d[i];
    }
#endif
}

bool Net_HostnameOk(const char *h) {
    size_t l = strlen(h);
    if ((l == 0) || (l > 32)) return false;
    for (size_t k = 0; k < l; k++)
        if (!isalnum((unsigned char)h[k]) && (h[k] != '-') && (h[k] != '.')) return false;
    return true;
}

// "none" or "h:g[,h:g...]", ports 1-65535
bool Net_ParseFwd(const char *p, NET_FWD *f, int *n) {
    NET_FWD tmp[NET_FWD_MAX];
    int k = 0;
    if (strcasecmp(p, "none") == 0) { *n = 0; return true; }
    while (*p) {
        char *e;
        long h = strtol(p, &e, 10);
        if ((e == p) || (*e != ':')) return false;
        p = e + 1;
        long g = strtol(p, &e, 10);
        if (e == p) return false;
        if ((h < 1) || (h > 65535) || (g < 1) || (g > 65535) || (k >= NET_FWD_MAX)) return false;
        tmp[k].host = (WORD)h;
        tmp[k].guest = (WORD)g;
        k++;
        p = e;
        if (*p == ',') {
            p++;
            if (*p == 0) return false;      // trailing comma (a space cuts the config parameter)
        } else if (*p) {
            return false;
        }
    }
    memcpy(f, tmp, sizeof(NET_FWD) * (size_t)k);
    *n = k;
    return true;
}

bool Net_ConfigLine(const char *word, const char *param) {
    if (strcmp(word, "NET_SLIRP_HOSTNAME") == 0) {
        if (Net_HostnameOk(param))
            snprintf(NetCfg.hostname, sizeof(NetCfg.hostname), "%s", param);
        else
            fprintf(stderr, "NET_SLIRP_HOSTNAME %s: 1 to 32 letters, digits, '-' or '.', %s kept\n", param, NetCfg.hostname);
        return true;
    }
    if ((strcmp(word, "NET_HOSTFWD_TCP") == 0) || (strcmp(word, "NET_HOSTFWD_UDP") == 0)) {
        bool udp = (word[12] == 'U');
        if (!Net_ParseFwd(param, udp ? NetCfg.udp : NetCfg.tcp, udp ? &NetCfg.nUdp : &NetCfg.nTcp))
            fprintf(stderr, "%s %s: \"none\" or host:guest[,host:guest...] without spaces expected (at most %d), previous value kept\n",
                    word, param, NET_FWD_MAX);
        return true;
    }
    return false;
}

void Net_FormatFwd(char *buf, size_t len, const NET_FWD *f, int n) {
    size_t k = 0;
    buf[0] = 0;
    if (n == 0) { snprintf(buf, len, "none"); return; }
    for (int i = 0; (i < n) && (k < len); i++)
        k += (size_t)snprintf(buf + k, len - k, "%s%u:%u", i ? "," : "", f[i].host, f[i].guest);
}

void Net_ConfigSave(FILE *fd) {
    char b[NET_FWD_MAX * 12 + 8];
    fprintf(fd, "# Network (slirp %s/%s, gateway %s, DNS %s, guest %s, fixed): DHCP host name,\n",
            NET_SLIRP_NETWORK, NET_SLIRP_NETMASK, NET_SLIRP_HOST, NET_SLIRP_DNS, NET_SLIRP_DHCP);
    fprintf(fd, "# host -> guest port forwarding host:guest[,host:guest...] (no spaces) or none, applied at start-up\n");
    fprintf(fd, "NET_SLIRP_HOSTNAME %s\n", NetCfg.hostname);
    Net_FormatFwd(b, sizeof(b), NetCfg.tcp, NetCfg.nTcp);
    fprintf(fd, "NET_HOSTFWD_TCP %s\n", b);
    Net_FormatFwd(b, sizeof(b), NetCfg.udp, NetCfg.nUdp);
    fprintf(fd, "NET_HOSTFWD_UDP %s\n", b);
}

static bool net_cfg_same(const NET_CONFIG *a, const NET_CONFIG *b) {
    return (strcmp(a->hostname, b->hostname) == 0)
        && (a->nTcp == b->nTcp) && (a->nUdp == b->nUdp)
        && (memcmp(a->tcp, b->tcp, sizeof(NET_FWD) * (size_t)a->nTcp) == 0)
        && (memcmp(a->udp, b->udp, sizeof(NET_FWD) * (size_t)a->nUdp) == 0);
}

bool Net_Running(void) {
    return netStarted;
}

bool Net_Pending(void) {
    return netStarted && !net_cfg_same(&NetCfg, &netRun);
}

void Net_ConfigCheck(void) {
    if (Net_Pending())
        fprintf(stderr, "NET settings changed: applied at the next start of the emulator\n");
}

//################
//#
//#    Interface publique
//#
//################

bool Net_Init(void) {
#ifdef NET_OFF
    return false;            // (return 0 / false depending on the function type)
#endif
    rxq_head = rxq_count = 0;
    rxq_drops = 0;
    pcap_open();
#ifdef NET_USE_SLIRP
    if (slirp == NULL) {
        netRun = NetCfg;
        netStarted = slirp_start();
        return netStarted;
    }
    return true;
#else
    fprintf(stderr, "NET no backend (frames discarded)\n");
    return true;
#endif
}

void Net_Exit(void) {
#ifdef NET_USE_SLIRP
    if (slirp) {
        slirp_cleanup(slirp);
        slirp = NULL;
    }
#endif
#ifdef NET_PCAP_FILE
    if (pcap_fd) {
        fclose(pcap_fd);
        pcap_fd = NULL;
    }
#endif
}

// LANCE -> wire. Returns len if the frame was sent, 0 otherwise (loss of carrier).
int Net_Send(const BYTE *frame, int len) {
#ifdef NET_OFF
    return 0;
#endif
#ifdef DEBUG_NET
    fprintf(stderr, "NET guest -> wire %d bytes\n", len);
#endif
    pcap_write(frame, len);
#ifdef NET_USE_SLIRP
    if (slirp) {
        slirp_input(slirp, frame, len);     // may call cb_send_packet (ARP...)
    }
#endif
    return len;                             // no engine: the wire is simply empty
}

void Net_Poll(void) {
#ifdef NET_USE_SLIRP
    if (slirp) {
        slirp_poll();
    }
#endif
}

// frames received from the host network and not yet given to the LANCE
int Net_RxQueued(void) {
    return rxq_count;
}

void Net_RxPump(void) {
#ifdef NET_OFF
    return;
#endif
    while (rxq_count) {
        NET_FRAME *f = &rxq[rxq_head];
        int r = Lance_Receive(f->data, f->len);
        if (r == 0) return;                 // receiver busy: will retry
        rxq_head = (rxq_head + 1) % RXQ_SIZE;
        rxq_count--;
        if (r > 0) return;                  // one frame at a time (receive duration)
        // r < 0: frame ignored (receiver off, filter) -> next one
    }
}

// s94: the connections of the host side are not part of a snapshot; frames received for the
// previous guest are dropped
void Net_Snapshot(SNAP *s) {
    if (Snapshot_Mode(s) == SNAP_LOAD)
        rxq_head = rxq_count = 0;
}
