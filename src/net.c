/* net.c - thin portable layer over non-blocking IPv4 sockets. */
#ifdef _WIN32
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#else
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "net.h"
#include "plat.h"

#ifdef _WIN32
typedef SOCKET OsSock;
typedef int OsLen;
typedef int OsSize;
#define OS_BAD        INVALID_SOCKET
#define os_error()    WSAGetLastError()
#define os_close(s)   closesocket(s)
#define ERR_AGAIN(e)  ((e) == WSAEWOULDBLOCK || (e) == WSAEINPROGRESS)
#define ERR_INTR(e)   ((e) == WSAEINTR)
#define ERR_REFUSED   WSAECONNREFUSED
#define ERR_NO_HOST(e) ((e) == WSAEHOSTUNREACH || (e) == WSAENETUNREACH || \
                        (e) == WSAEHOSTDOWN || (e) == WSAENETDOWN || \
                        (e) == WSAEADDRNOTAVAIL)
#define SHUT_WR       SD_SEND
#else
typedef int OsSock;
typedef socklen_t OsLen;
typedef size_t OsSize;
#define OS_BAD        (-1)
#define os_error()    errno
#define os_close(s)   close(s)
#define ERR_AGAIN(e)  ((e) == EAGAIN || (e) == EWOULDBLOCK || \
                       (e) == EINPROGRESS)
#define ERR_INTR(e)   ((e) == EINTR)
#define ERR_REFUSED   ECONNREFUSED
#define ERR_NO_HOST(e) ((e) == EHOSTUNREACH || (e) == ENETUNREACH || \
                        (e) == EHOSTDOWN || (e) == ENETDOWN || \
                        (e) == EADDRNOTAVAIL)
#endif

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0 /* Windows has no SIGPIPE; macOS uses SO_NOSIGPIPE */
#endif

#define LISTEN_BACKLOG 16
#define IFACE_MAX      32

static uint64_t clock_skip;

/* ---- start, stop, clock ----------------------------------------------- */

int net_init(void)
{
#ifdef _WIN32
    WSADATA data;
    return WSAStartup(MAKEWORD(2, 2), &data) == 0 ? 0 : -1;
#else
    return 0;
#endif
}

void net_shutdown(void)
{
#ifdef _WIN32
    WSACleanup();
#endif
}

uint64_t net_now_ms(void)
{
    return plat_now_ms() + clock_skip;
}

void net_skip_ms(unsigned ms)
{
    clock_skip += ms;
}

/* ---- helpers ---------------------------------------------------------- */

static struct sockaddr_in to_os(uint32_t ip, uint16_t port)
{
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_addr.s_addr = htonl(ip);
    sa.sin_port = htons(port);
    return sa;
}

static NetAddr from_os(const struct sockaddr_in *sa)
{
    NetAddr a;
    a.ip = ntohl(sa->sin_addr.s_addr);
    a.port = ntohs(sa->sin_port);
    return a;
}

/* The address inside a generic sockaddr handed out by the system. */
static uint32_t ip_of(const struct sockaddr *any)
{
    struct sockaddr_in sa;
    size_t len = sizeof sa;
    memset(&sa, 0, sizeof sa);
#ifdef __APPLE__
    if (any->sa_len < len) /* netmasks come without their trailing zeros */
        len = any->sa_len;
#endif
    memcpy(&sa, any, len);
    return from_os(&sa).ip;
}

static void set_flag(OsSock s, int level, int option)
{
    int on = 1;
    setsockopt(s, level, option, (const char *)&on, sizeof on);
}

static int set_nonblocking(OsSock s)
{
#ifdef _WIN32
    u_long on = 1;
    return ioctlsocket(s, FIONBIO, &on) == 0 ? 0 : -1;
#else
    int flags = fcntl(s, F_GETFL, 0);
    return flags >= 0 && fcntl(s, F_SETFL, flags | O_NONBLOCK) == 0 ? 0 : -1;
#endif
}

/* Common setup of every socket; closes it and returns NET_NONE on failure. */
static NetSock prepare(OsSock s, int tcp)
{
    if (s == OS_BAD)
        return NET_NONE;
    if (set_nonblocking(s) != 0) {
        os_close(s);
        return NET_NONE;
    }
#ifdef SO_NOSIGPIPE
    set_flag(s, SOL_SOCKET, SO_NOSIGPIPE);
#endif
    if (tcp)
        set_flag(s, IPPROTO_TCP, TCP_NODELAY); /* tiny, urgent messages */
    return (NetSock)s;
}

/* Take the port for ourselves alone. Windows would otherwise let another
 * program bind on top of us, while its default is already right for quick
 * restarts; POSIX needs SO_REUSEADDR for those, on TCP only: for UDP it would
 * allow two hosts to share a port. */
static int bind_port(NetSock s, uint16_t port, int tcp)
{
    struct sockaddr_in sa = to_os(INADDR_ANY, port);
#ifdef _WIN32
    (void)tcp;
    set_flag((OsSock)s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE);
#else
    if (tcp)
        set_flag((OsSock)s, SOL_SOCKET, SO_REUSEADDR);
#endif
    return bind((OsSock)s, (struct sockaddr *)&sa, sizeof sa);
}

void net_close(NetSock *s)
{
    if (*s != NET_NONE)
        os_close((OsSock)*s);
    *s = NET_NONE;
}

/* ---- TCP -------------------------------------------------------------- */

NetSock net_tcp_listen(uint16_t port)
{
    NetSock s = prepare(socket(AF_INET, SOCK_STREAM, IPPROTO_TCP), 1);
    if (s == NET_NONE)
        return NET_NONE;
    if (bind_port(s, port, 1) != 0 ||
        listen((OsSock)s, LISTEN_BACKLOG) != 0)
        net_close(&s);
    return s;
}

NetSock net_tcp_accept(NetSock listener, NetAddr *from)
{
    struct sockaddr_in sa;
    OsLen len = sizeof sa;
    OsSock s;

    memset(&sa, 0, sizeof sa);
    do {
        s = accept((OsSock)listener, (struct sockaddr *)&sa, &len);
    } while (s == OS_BAD && ERR_INTR(os_error()));
    *from = from_os(&sa);
    return prepare(s, 1);
}

static NetStatus status_of(int error)
{
    if (ERR_AGAIN(error) || ERR_INTR(error))
        return NET_PENDING;
    if (error == ERR_REFUSED)
        return NET_REFUSED;
    return ERR_NO_HOST(error) ? NET_UNREACHABLE : NET_FAILED;
}

NetSock net_tcp_connect(NetAddr to, NetStatus *status)
{
    struct sockaddr_in sa = to_os(to.ip, to.port);
    NetSock s = prepare(socket(AF_INET, SOCK_STREAM, IPPROTO_TCP), 1);

    *status = NET_FAILED;
    if (s == NET_NONE)
        return NET_NONE;
    if (connect((OsSock)s, (struct sockaddr *)&sa, sizeof sa) == 0)
        *status = NET_OK;
    else
        *status = status_of(os_error());
    if (*status != NET_OK && *status != NET_PENDING)
        net_close(&s);
    return s;
}

NetStatus net_tcp_status(NetSock s)
{
    int error = 0, ready;
    OsLen len = sizeof error;
#ifdef _WIN32
    /* A failed connect shows up in the exception set on Windows. */
    fd_set writable, failed;
    struct timeval now = {0, 0};
    FD_ZERO(&writable);
    FD_ZERO(&failed);
    FD_SET((OsSock)s, &writable);
    FD_SET((OsSock)s, &failed);
    ready = select(0, NULL, &writable, &failed, &now);
#else
    struct pollfd p; /* select() cannot handle large descriptors */
    p.fd = (OsSock)s;
    p.events = POLLOUT;
    p.revents = 0;
    ready = poll(&p, 1, 0);
#endif
    if (ready == 0)
        return NET_PENDING;
    if (ready < 0)
        return status_of(os_error());
    if (getsockopt((OsSock)s, SOL_SOCKET, SO_ERROR, (char *)&error,
                   &len) != 0)
        return NET_FAILED;
    return error ? status_of(error) : NET_OK;
}

int net_send(NetSock s, const void *buf, int len)
{
    int n;
    do {
        n = (int)send((OsSock)s, buf, (OsSize)len, MSG_NOSIGNAL);
    } while (n < 0 && ERR_INTR(os_error()));
    if (n >= 0)
        return n;
    return ERR_AGAIN(os_error()) ? 0 : -1;
}

int net_recv(NetSock s, void *buf, int cap)
{
    int n;
    do {
        n = (int)recv((OsSock)s, buf, (OsSize)cap, 0);
    } while (n < 0 && ERR_INTR(os_error()));
    if (n > 0)
        return n;
    return n < 0 && ERR_AGAIN(os_error()) ? 0 : -1;
}

void net_half_close(NetSock s)
{
    shutdown((OsSock)s, SHUT_WR);
}

/* ---- UDP -------------------------------------------------------------- */

NetSock net_udp_open(uint16_t port)
{
    NetSock s = prepare(socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP), 0);
    if (s == NET_NONE)
        return NET_NONE;
    set_flag((OsSock)s, SOL_SOCKET, SO_BROADCAST);
    if (bind_port(s, port, 0) != 0)
        net_close(&s);
    return s;
}

void net_udp_send(NetSock s, NetAddr to, const void *buf, int len)
{
    struct sockaddr_in sa = to_os(to.ip, to.port);
    /* Best effort: a missing route on one interface must not matter. */
    (void)sendto((OsSock)s, buf, (OsSize)len, MSG_NOSIGNAL,
                 (struct sockaddr *)&sa, sizeof sa);
}

int net_udp_recv(NetSock s, NetAddr *from, void *buf, int cap)
{
    struct sockaddr_in sa;
    OsLen len = sizeof sa;
    int n;

    memset(&sa, 0, sizeof sa);
    n = (int)recvfrom((OsSock)s, buf, (OsSize)cap, 0, (struct sockaddr *)&sa,
                      &len);
    if (n > 0) {
        *from = from_os(&sa);
        return n;
    }
    /* Windows reports "port unreachable" replies to earlier sends and too
     * long datagrams as errors here; the next datagram may well be fine. */
    return n < 0 && ERR_AGAIN(os_error()) ? 0 : -1;
}

/* ---- addresses -------------------------------------------------------- */

int net_parse_ip(const char *text, uint32_t *ip)
{
    uint32_t value = 0;
    int part;
    for (part = 0; part < 4; part++) {
        unsigned n = 0;
        int digits = 0;
        while (*text >= '0' && *text <= '9' && digits < 4) {
            n = n * 10 + (unsigned)(*text++ - '0');
            digits++;
        }
        if (digits < 1 || digits > 3 || n > 255 ||
            *text != (part < 3 ? '.' : '\0'))
            return -1;
        if (part < 3)
            text++;
        value = value << 8 | n;
    }
    *ip = value;
    return 0;
}

int net_resolve(const char *name, uint32_t *ip)
{
    struct addrinfo hints, *found = NULL;

    if (net_parse_ip(name, ip) == 0)
        return 0;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(name, NULL, &hints, &found) != 0 || !found)
        return -1;
    *ip = ip_of(found->ai_addr);
    freeaddrinfo(found);
    return 0;
}

void net_format_ip(uint32_t ip, char *out, size_t cap)
{
    snprintf(out, cap, "%u.%u.%u.%u", (unsigned)(ip >> 24),
             (unsigned)(ip >> 16 & 255), (unsigned)(ip >> 8 & 255),
             (unsigned)(ip & 255));
}

void net_format(NetAddr a, char *out, size_t cap)
{
    char ip[16];
    net_format_ip(a.ip, ip, sizeof ip);
    snprintf(out, cap, "%s:%u", ip, (unsigned)a.port);
}

/* ---- interfaces ------------------------------------------------------- */

/* The source address the system would use to leave this network: a strong hint
 * for the real LAN. Connecting a UDP socket only consults the routing table;
 * nothing is sent, and 192.0.2.1 is reserved for documentation anyway. */
static uint32_t default_route_ip(void)
{
    struct sockaddr_in to = to_os(0xC0000201u, 9), self;
    OsLen len = sizeof self;
    NetSock s = prepare(socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP), 0);
    uint32_t ip = 0;

    memset(&self, 0, sizeof self);
    if (s == NET_NONE)
        return 0;
    if (connect((OsSock)s, (struct sockaddr *)&to, sizeof to) == 0 &&
        getsockname((OsSock)s, (struct sockaddr *)&self, &len) == 0)
        ip = from_os(&self).ip;
    net_close(&s);
    return ip;
}

static int is_private(uint32_t ip)
{
    return ip >> 24 == 10 || ip >> 20 == 0xAC1 || ip >> 16 == 0xC0A8;
}

static int score_iface(uint32_t ip, int is_virtual, uint32_t route_ip)
{
    int score = 0;
    if (ip >> 16 == 0xA9FE) /* 169.254: no DHCP server answered */
        score -= 200;
    if (is_virtual)
        score -= 100;
    if (ip == route_ip)
        score += 50;
    if (is_private(ip))
        score += 20;
    return score;
}

static void add_iface(NetIface *list, int *count, uint32_t ip, uint32_t mask,
                      int score)
{
    int i;
    if (*count == IFACE_MAX || ip == 0 || ip >> 24 == 127)
        return;
    /* Insertion sort; equal scores keep the system's order. */
    for (i = (*count)++; i > 0 && list[i - 1].score < score; i--)
        list[i] = list[i - 1];
    list[i].ip = ip;
    list[i].mask = mask;
    list[i].score = score;
}

#ifdef _WIN32

/* Case-insensitive search in the adapter's name, ASCII only. */
static int mentions(const wchar_t *name, const char *word)
{
    size_t i;
    for (; name && *name; name++) {
        for (i = 0; word[i]; i++) {
            wchar_t c = name[i];
            if (c >= L'A' && c <= L'Z')
                c = (wchar_t)(c - L'A' + L'a');
            if (c != (wchar_t)word[i])
                break;
        }
        if (!word[i])
            return 1;
    }
    return 0;
}

static int is_virtual_adapter(const IP_ADAPTER_ADDRESSES *a)
{
    static const char *const words[] = {
        "virtual", "hyper-v", "vethernet", "wsl", "vmware", "vbox", "vpn",
        "docker", "wireguard", "wintun", "tap-", "tunnel", "tailscale",
        "zerotier", "hamachi", "loopback", "bluetooth"
    };
    size_t i;
    if (a->IfType != IF_TYPE_ETHERNET_CSMACD && a->IfType != IF_TYPE_IEEE80211)
        return 1;
    for (i = 0; i < sizeof words / sizeof words[0]; i++)
        if (mentions(a->Description, words[i]) ||
            mentions(a->FriendlyName, words[i]))
            return 1;
    return 0;
}

static int list_ifaces(NetIface *list)
{
    const ULONG flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST |
                        GAA_FLAG_SKIP_DNS_SERVER;
    const uint32_t route_ip = default_route_ip();
    IP_ADAPTER_ADDRESSES *all = NULL, *a;
    ULONG size = 16 * 1024, result = ERROR_BUFFER_OVERFLOW;
    int count = 0, tries;

    /* The list can grow between two calls, hence the loop. */
    for (tries = 0; tries < 4 && result == ERROR_BUFFER_OVERFLOW; tries++) {
        free(all);
        all = malloc(size);
        if (!all)
            return 0;
        result = GetAdaptersAddresses(AF_INET, flags, NULL, all, &size);
    }
    for (a = result == NO_ERROR ? all : NULL; a; a = a->Next) {
        const IP_ADAPTER_UNICAST_ADDRESS *u;
        if (a->OperStatus != IfOperStatusUp)
            continue;
        for (u = a->FirstUnicastAddress; u; u = u->Next) {
            unsigned bits = u->OnLinkPrefixLength;
            uint32_t ip;
            if (u->Address.lpSockaddr->sa_family != AF_INET)
                continue;
            ip = ip_of(u->Address.lpSockaddr);
            add_iface(list, &count, ip,
                      bits == 0 || bits > 32 ? 0xFFFFFFFFu
                                             : 0xFFFFFFFFu << (32 - bits),
                      score_iface(ip, is_virtual_adapter(a), route_ip));
        }
    }
    free(all);
    return count;
}

#else

static int is_virtual_adapter(const struct ifaddrs *a)
{
    static const char *const prefixes[] = {
        "docker", "br-", "bridge", "veth", "virbr", "vmnet", "vboxnet",
        "vnic", "tun", "tap", "utun", "wg", "tailscale", "zt", "ham", "ppp",
        "ipsec", "lxc", "lxd", "podman", "cni", "flannel", "awdl", "llw"
    };
    size_t i;
    if (a->ifa_flags & IFF_POINTOPOINT)
        return 1;
    for (i = 0; i < sizeof prefixes / sizeof prefixes[0]; i++)
        if (strncmp(a->ifa_name, prefixes[i], strlen(prefixes[i])) == 0)
            return 1;
    return 0;
}

static int list_ifaces(NetIface *list)
{
    const uint32_t route_ip = default_route_ip();
    struct ifaddrs *all = NULL, *a;
    int count = 0;

    if (getifaddrs(&all) != 0)
        return 0;
    for (a = all; a; a = a->ifa_next) {
        uint32_t ip;
        if (!a->ifa_addr || a->ifa_addr->sa_family != AF_INET ||
            !(a->ifa_flags & IFF_UP) || (a->ifa_flags & IFF_LOOPBACK))
            continue;
        ip = ip_of(a->ifa_addr);
        add_iface(list, &count, ip,
                  a->ifa_netmask ? ip_of(a->ifa_netmask) : 0xFFFFFFFFu,
                  score_iface(ip, is_virtual_adapter(a), route_ip));
    }
    freeifaddrs(all);
    return count;
}

#endif

int net_interfaces(NetIface *out, int max)
{
    NetIface list[IFACE_MAX];
    int count = list_ifaces(list);
    if (count > max)
        count = max;
    if (count > 0)
        memcpy(out, list, (size_t)count * sizeof *out);
    return count;
}
