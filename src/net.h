/* net.h - thin portable layer over non-blocking IPv4 sockets.
 *
 * Hides the differences between Winsock and BSD sockets so that the LAN code
 * above it has no #ifdefs. Nothing here blocks except net_resolve().
 */
#ifndef CLUDO_NET_H
#define CLUDO_NET_H

#include <stddef.h>
#include <stdint.h>

/* Wide enough for a Windows SOCKET, so callers need no system headers. */
typedef intptr_t NetSock;
#define NET_NONE ((NetSock)-1)

typedef struct {
    uint32_t ip; /* both fields in host byte order */
    uint16_t port;
} NetAddr;

#define NET_LOOPBACK  0x7F000001u
#define NET_BROADCAST 0xFFFFFFFFu
#define NET_ADDR_CAP  22 /* "255.255.255.255:65535" */

typedef enum {
    NET_OK,
    NET_PENDING,
    NET_REFUSED,     /* the machine answered: nothing listens there */
    NET_UNREACHABLE,
    NET_FAILED
} NetStatus;

int net_init(void); /* 0 ok, -1 failure */
void net_shutdown(void);

/* The clock behind every network timeout. Tests jump ahead with net_skip_ms()
 * so that timeouts can be exercised without waiting for them. */
uint64_t net_now_ms(void);
void net_skip_ms(unsigned ms);

/* ---- TCP. Functions returning NetSock give NET_NONE on failure. -------- */
NetSock net_tcp_listen(uint16_t port);
NetSock net_tcp_accept(NetSock listener, NetAddr *from); /* never waits */
NetSock net_tcp_connect(NetAddr to, NetStatus *status);
NetStatus net_tcp_status(NetSock s); /* how a pending connect is doing */

/* Bytes handled, 0 when it would block, -1 when the connection is over. */
int net_send(NetSock s, const void *buf, int len);
int net_recv(NetSock s, void *buf, int cap);
void net_half_close(NetSock s); /* no more sends; the peer sees the end */

/* ---- UDP --------------------------------------------------------------- */
NetSock net_udp_open(uint16_t port); /* 0 = any free port */
void net_udp_send(NetSock s, NetAddr to, const void *buf, int len);
/* Datagram size, 0 when nothing is waiting, -1 for one to be skipped. */
int net_udp_recv(NetSock s, NetAddr *from, void *buf, int cap);

void net_close(NetSock *s); /* accepts NET_NONE and resets *s to it */

/* ---- addresses --------------------------------------------------------- */
int net_parse_ip(const char *text, uint32_t *ip);  /* strict "a.b.c.d"      */
int net_resolve(const char *name, uint32_t *ip);   /* may block on a lookup */
void net_format_ip(uint32_t ip, char *out, size_t cap);
void net_format(NetAddr a, char *out, size_t cap); /* "a.b.c.d:port"        */

typedef struct {
    uint32_t ip, mask;
    int score; /* higher = more likely to be the real LAN */
} NetIface;

/* This machine's active interfaces, best first, without loopback. */
int net_interfaces(NetIface *out, int max);

#endif
