/* lan_scan.c - finding games on the local network.
 *
 * The scanner asks, hosts answer it directly. So only hosts need an open port,
 * and scanning needs no permission from the firewall.
 */
#include <stdlib.h>
#include <string.h>

#include "lan.h"
#include "net.h"
#include "plat.h"
#include "proto.h"
#include "text.h"

#define ASK_MS           1000
#define FORGET_MS        4000
#define REFRESH_ROUNDS   5    /* look for new interfaces every n-th round */
#define ROOMS            32
#define IFACES           16
#define ANSWERS_PER_POLL 64

typedef struct {
    LanRoom room;
    uint32_t id;
    uint32_t ip;
    uint64_t confirmed_ms; /* when `ip` itself was last heard */
} Found;

struct LanScan {
    NetSock sock;
    uint16_t first_port;
    uint32_t nonce; /* answers must repeat it, so nobody can spray us */
    unsigned rounds;
    uint64_t asked_ms;
    NetIface iface[IFACES];
    int ifaces;
    Found found[ROOMS]; /* in the order they were first heard */
    int count;
};

LanScan *lan_scan_open_at(uint16_t first_port)
{
    LanScan *s = calloc(1, sizeof *s);
    if (!s)
        return NULL;
    s->sock = net_udp_open(0);
    if (s->sock == NET_NONE) {
        free(s);
        return NULL;
    }
    s->first_port = first_port;
    plat_entropy(&s->nonce, sizeof s->nonce);
    return s;
}

LanScan *lan_scan_open(void)
{
    return lan_scan_open_at(LAN_PORT);
}

void lan_scan_close(LanScan *s)
{
    if (!s)
        return;
    net_close(&s->sock);
    free(s);
}

/* ---- asking ----------------------------------------------------------- */

static void ask_at(LanScan *s, uint32_t ip)
{
    uint8_t probe[PROBE_SIZE];
    int len = probe_encode(s->nonce, probe);
    int i;
    for (i = 0; i < LAN_PORT_TRIES; i++) {
        NetAddr to;
        to.ip = ip;
        to.port = (uint16_t)(s->first_port + i);
        net_udp_send(s->sock, to, probe, len);
    }
}

/* The limited broadcast leaves through one interface only on some systems,
 * hence the broadcast address of every interface as well. */
static void ask_everywhere(LanScan *s)
{
    int i;
    if (s->rounds++ % REFRESH_ROUNDS == 0)
        s->ifaces = net_interfaces(s->iface, IFACES);
    for (i = 0; i < s->ifaces; i++) {
        uint32_t hosts = ~s->iface[i].mask;
        if (hosts > 1) /* a /31 or /32 has no broadcast address */
            ask_at(s, s->iface[i].ip | hosts);
    }
    ask_at(s, NET_BROADCAST);
    ask_at(s, NET_LOOPBACK);
}

/* ---- listening -------------------------------------------------------- */

static int is_loopback(uint32_t ip)
{
    return ip >> 24 == 127;
}

static Found *entry_for(LanScan *s, const Answer *a, NetAddr from)
{
    Found *f;
    int i;
    for (i = 0; i < s->count; i++)
        if (s->found[i].id == a->id)
            return &s->found[i];
    if (s->count == ROOMS)
        return NULL;
    f = &s->found[s->count++];
    memset(f, 0, sizeof *f);
    f->id = a->id;
    f->ip = from.ip;
    return f;
}

static void note_answer(LanScan *s, const Answer *a, NetAddr from)
{
    const uint64_t now = net_now_ms();
    Found *f = entry_for(s, a, from);

    if (!f)
        return;
    /* One host is often heard through several addresses. Settle on one, so
     * that the list does not flicker, but prefer one other devices can use
     * and let go of one that no longer answers. */
    if (from.ip != f->ip &&
        ((is_loopback(f->ip) && !is_loopback(from.ip)) ||
         now - f->confirmed_ms > FORGET_MS))
        f->ip = from.ip;
    if (from.ip == f->ip) {
        f->confirmed_ms = now;
        net_format(from, f->room.address, sizeof f->room.address);
    }
    text_copy(f->room.room, sizeof f->room.room, a->room);
    text_copy(f->room.host, sizeof f->room.host, a->host);
    f->room.players = a->players;
    f->room.seats = a->seats;
    f->room.playing = a->playing;
    f->room.compatible = a->version == LAN_PROTOCOL;
    f->room.seen_ms = now;
}

static void forget_silent(LanScan *s)
{
    const uint64_t now = net_now_ms();
    int i, kept = 0;
    for (i = 0; i < s->count; i++)
        if (now - s->found[i].room.seen_ms <= FORGET_MS)
            s->found[kept++] = s->found[i];
    s->count = kept;
}

void lan_scan_poll(LanScan *s)
{
    uint8_t buf[2 * PROBE_SIZE];
    int n;

    for (n = 0; n < ANSWERS_PER_POLL; n++) {
        NetAddr from;
        Answer a;
        int len = net_udp_recv(s->sock, &from, buf, sizeof buf);
        if (len == 0)
            break;
        if (len > 0 && answer_decode(buf, len, &a) == 0 &&
            a.nonce == s->nonce)
            note_answer(s, &a, from);
    }
    forget_silent(s);
    if (s->rounds == 0 || net_now_ms() - s->asked_ms >= ASK_MS) {
        s->asked_ms = net_now_ms();
        ask_everywhere(s);
    }
}

int lan_scan_list(LanScan *s, LanRoom *out, int max)
{
    int i, n = s->count < max ? s->count : max;
    for (i = 0; i < n; i++)
        out[i] = s->found[i].room;
    return n;
}

/* ---- own addresses ---------------------------------------------------- */

int lan_local_addresses(char out[][16], int max)
{
    NetIface list[IFACES];
    int i, n = net_interfaces(list, max < IFACES ? max : IFACES);
    for (i = 0; i < n; i++)
        net_format_ip(list[i].ip, out[i], 16);
    return n;
}
