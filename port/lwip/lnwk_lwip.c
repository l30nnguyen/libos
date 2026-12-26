/* lnwk.h on lwIP 2.x (LWIP_SOCKET, LWIP_DNS for names). Uses lwip_* names,
 * so it builds with or without LWIP_COMPAT_SOCKETS. */
#include <stdlib.h>
#include <string.h>
#include "lnwk.h"
#include "lwip/netif.h"
#include "lwip/tcpip.h"
#include "lwip/ip_addr.h"

#if LWIP_TCPIP_CORE_LOCKING
#define _NETIF_LOCK()	LOCK_TCPIP_CORE()
#define _NETIF_UNLOCK()	UNLOCK_TCPIP_CORE()
#else
#define _NETIF_LOCK()
#define _NETIF_UNLOCK()
#endif

#ifndef NETIF_FOREACH	/* lwIP < 2.1 */
#define NETIF_FOREACH(n)	for ((n) = netif_list; (n) != NULL; (n) = (n)->next)
#endif

int lnwk_close(int fd)
{
	if (fd < 0)
		return LOS_EINVAL;
	return lwip_close(fd) == 0 ? LOS_OK : LOS_ERR;
}

/* FIONBIO, not O_NONBLOCK: libc headers and lwIP may give O_NONBLOCK different
 * values. The previous state is read by comparing F_GETFL before and after
 * setting non-blocking. */
int lnwk_nonblock(int fd, int on)
{
	int one = 1, off = 0, before, after;

	before = lwip_fcntl(fd, F_GETFL, 0);
	if (before < 0 || lwip_ioctl(fd, FIONBIO, &one) != 0)
		return LOS_ERR;
	after = lwip_fcntl(fd, F_GETFL, 0);
	if (!on && lwip_ioctl(fd, FIONBIO, &off) != 0)
		return LOS_ERR;
	return before == after ? 1 : 0;
}

int lnwk_sock_error(int fd, int passing)
{
	struct sockaddr_storage peer;
	socklen_t len = sizeof(int), plen = sizeof(peer);
	int err = 0, type = 0, lis = 0;

	if (fd < 0 || getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) != 0)
		return EBADF;
	if (err != 0)
		return err;
	len = sizeof(type);
	if (getsockopt(fd, SOL_SOCKET, SO_TYPE, &type, &len) != 0 || type != SOCK_STREAM)
		return passing;
	/* lwIP hands a TCP error to the first call that meets it, then forgets
	 * it: a connection that is gone has no peer any more (nor has a
	 * listening socket). */
	if (getpeername(fd, (struct sockaddr *)&peer, &plen) == 0)
		return passing;
	len = sizeof(lis);
	if (getsockopt(fd, SOL_SOCKET, SO_ACCEPTCONN, &lis, &len) == 0 && lis)
		return passing;
	return ECONNRESET;
}

int lnwk_local_addrs(int family, lnwk_addr_t *out, int max)
{
	struct netif *nif;
	int n = 0;

	if (out == NULL || max < 0)
		return LOS_EINVAL;
	_NETIF_LOCK();
	NETIF_FOREACH(nif) {
		if (!netif_is_up(nif) || !netif_is_link_up(nif) || (nif->flags & NETIF_FLAG_BROADCAST) == 0)
			continue;	/* no broadcast flag: loopback */
#if LWIP_IPV4
		if (n < max && (family == AF_UNSPEC || family == AF_INET)) {
			const ip4_addr_t *ip4 = netif_ip4_addr(nif);
			if (ip4 != NULL && !ip4_addr_isany(ip4) && !ip4_addr_isloopback(ip4)) {
				struct sockaddr_in *sin = (struct sockaddr_in *)&out[n].addr;
				memset(&out[n], 0, sizeof(out[n]));
				sin->sin_len = sizeof(*sin);
				sin->sin_family = AF_INET;
				sin->sin_addr.s_addr = ip4_addr_get_u32(ip4);
				out[n].len = sizeof(*sin);
				n++;
			}
		}
#endif
#if LWIP_IPV6
		if (family == AF_UNSPEC || family == AF_INET6) {
			int i;
			for (i = 0; i < LWIP_IPV6_NUM_ADDRESSES && n < max; i++) {
				const ip6_addr_t *ip6 = netif_ip6_addr(nif, i);
				struct sockaddr_in6 *sin6;
				if (!ip6_addr_isvalid(netif_ip6_addr_state(nif, i)) || ip6_addr_islinklocal(ip6))
					continue;
				sin6 = (struct sockaddr_in6 *)&out[n].addr;
				memset(&out[n], 0, sizeof(out[n]));
				sin6->sin6_len = sizeof(*sin6);
				sin6->sin6_family = AF_INET6;
				inet6_addr_from_ip6addr(&sin6->sin6_addr, ip6);
				out[n].len = sizeof(*sin6);
				n++;
			}
		}
#endif
	}
	_NETIF_UNLOCK();
	return n;
}

/* lwIP's getaddrinfo needs a name: the wildcard or loopback address. */
static int _no_host(const char *port, int family, int flags, lnwk_addr_t *out, int max)
{
	unsigned long p = 0;
	char *end;

	if (port != NULL) {
		p = strtoul(port, &end, 10);
		if (*port == '\0' || *end != '\0' || p > 65535)
			return LOS_EINVAL;
	}
	if (max == 0)
		return 0;
	memset(&out[0], 0, sizeof(out[0]));
#if LWIP_IPV6
	if (family == AF_INET6) {
		struct sockaddr_in6 *a = (struct sockaddr_in6 *)&out[0].addr;
		a->sin6_len = sizeof(*a);
		a->sin6_family = AF_INET6;
		a->sin6_port = lwip_htons((u16_t)p);
		if (!(flags & LNWK_PASSIVE))
			a->sin6_addr.s6_addr[15] = 1;	/* ::1 */
		out[0].len = sizeof(*a);
		return 1;
	}
#endif
	if (family != AF_UNSPEC && family != AF_INET)
		return LOS_ENOTFOUND;
	{
		struct sockaddr_in *a = (struct sockaddr_in *)&out[0].addr;
		a->sin_len = sizeof(*a);
		a->sin_family = AF_INET;
		a->sin_port = lwip_htons((u16_t)p);
		a->sin_addr.s_addr = (flags & LNWK_PASSIVE) ? PP_HTONL(INADDR_ANY) : PP_HTONL(INADDR_LOOPBACK);
		out[0].len = sizeof(*a);
	}
	return 1;
}

int lnwk_resolve(const char *host, const char *port, int family, int socktype,
		int flags, lnwk_addr_t *out, int max)
{
	struct addrinfo hints, *list = NULL, *ai;
	int n = 0, rc;

	if (out == NULL || max < 0)
		return LOS_EINVAL;
	if (host == NULL)
		return _no_host(port, family, flags, out, max);
	if (flags & LNWK_NUMERIC) {
		ip_addr_t a;
		if (!ipaddr_aton(host, &a))
			return LOS_ENOTFOUND;
	}
	memset(&hints, 0, sizeof(hints));
	hints.ai_family = family;
	hints.ai_socktype = socktype;
	if (flags & LNWK_NUMERIC)
		hints.ai_flags |= AI_NUMERICHOST;
	rc = lwip_getaddrinfo(host, port, &hints, &list);
	if (rc != 0) {
		if (rc == EAI_MEMORY)
			return LOS_ENOMEM;
		if (rc == EAI_FAIL)
			return LOS_EAGAIN;	/* lwIP: DNS timeout or no answer */
		return LOS_ENOTFOUND;
	}
	for (ai = list; ai != NULL && n < max; ai = ai->ai_next) {
		if ((ai->ai_family != AF_INET && ai->ai_family != AF_INET6) ||
		    ai->ai_addr == NULL || ai->ai_addrlen > sizeof(out[n].addr))
			continue;
		memset(&out[n], 0, sizeof(out[n]));
		memcpy(&out[n].addr, ai->ai_addr, ai->ai_addrlen);
		out[n].len = (socklen_t)ai->ai_addrlen;
		n++;
	}
	lwip_freeaddrinfo(list);
	return n;
}

int lnwk_buffers(int fd, int rcvbuf, int sndbuf)
{
	(void)fd; (void)rcvbuf; (void)sndbuf;	/* fixed at build time in lwIP */
	return LOS_OK;
}

/* ---- local IPC: no AF_UNIX, TCP on 127.0.0.1 at a port from the path ---- */

#ifndef LNWK_IPC_PORT_BASE
#define LNWK_IPC_PORT_BASE	43000
#define LNWK_IPC_PORT_SPAN	1000
#endif

static void _ipc_addr(const char *path, struct sockaddr_in *a)
{
	unsigned h = 5381;

	while (*path)
		h = h * 33 + (unsigned char)*path++;
	memset(a, 0, sizeof(*a));
	a->sin_len = sizeof(*a);
	a->sin_family = AF_INET;
	a->sin_addr.s_addr = PP_HTONL(INADDR_LOOPBACK);
	a->sin_port = lwip_htons((u16_t)(LNWK_IPC_PORT_BASE + h % LNWK_IPC_PORT_SPAN));
}

int lnwk_ipc_listen(const char *path, int backlog)
{
	struct sockaddr_in a;
	int fd, on = 1;

	if (path == NULL)
		return LOS_EINVAL;
	_ipc_addr(path, &a);
	fd = lwip_socket(AF_INET, SOCK_STREAM, 0);
	if (fd < 0)
		return LOS_ERR;
	lwip_setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
	if (lwip_bind(fd, (struct sockaddr *)&a, sizeof(a)) != 0 || lwip_listen(fd, backlog) != 0) {
		lwip_close(fd);
		return LOS_ERR;
	}
	return fd;
}

int lnwk_ipc_connect(const char *path)
{
	struct sockaddr_in a;
	int fd;

	if (path == NULL)
		return LOS_EINVAL;
	_ipc_addr(path, &a);
	fd = lwip_socket(AF_INET, SOCK_STREAM, 0);
	if (fd < 0)
		return LOS_ERR;
	if (lwip_connect(fd, (struct sockaddr *)&a, sizeof(a)) != 0) {
		lwip_close(fd);
		return LOS_ENOTFOUND;
	}
	return fd;
}

int lnwk_ipc_cleanup(const char *path)
{
	(void)path;	/* no socket file: the listener goes with its socket */
	return LOS_OK;
}
