/* lnwk.h parts common to every stack: plain BSD socket calls (on lwIP they
 * need LWIP_COMPAT_SOCKETS); stack differences go through lnwk_close and
 * lnwk_nonblock. */
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include "lnwk.h"

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL	0
#endif

int lnwk_addr_str(const struct sockaddr *sa, char *ip, size_t iplen, int *port)
{
	const void *a;
	int p;

	if (sa == NULL)
		return LOS_EINVAL;
	if (sa->sa_family == AF_INET) {
		a = &((const struct sockaddr_in *)sa)->sin_addr;
		p = ntohs(((const struct sockaddr_in *)sa)->sin_port);
#if LNWK_HAS_IPV6
	} else if (sa->sa_family == AF_INET6) {
		a = &((const struct sockaddr_in6 *)sa)->sin6_addr;
		p = ntohs(((const struct sockaddr_in6 *)sa)->sin6_port);
#endif
	} else {
		return LOS_EINVAL;
	}
	if (ip != NULL && (iplen == 0 || inet_ntop(sa->sa_family, a, ip, (socklen_t)iplen) == NULL))
		return LOS_EINVAL;
	if (port != NULL)
		*port = p;
	return LOS_OK;
}

int lnwk_route_ip(char *ip, size_t iplen)
{
	struct sockaddr_in dst;
	struct sockaddr_storage me;	/* storage, not sockaddr_in: lnwk_addr_str reads by family */
	socklen_t len = sizeof(me);
	int fd, ret = LOS_ERR;

	fd = socket(AF_INET, SOCK_DGRAM, 0);
	if (fd < 0)
		return LOS_ERR;
	memset(&dst, 0, sizeof(dst));
	dst.sin_family = AF_INET;
	dst.sin_port = htons(53);
	dst.sin_addr.s_addr = htonl(0x08080808);	/* any public address: UDP connect sends nothing */
	if (connect(fd, (struct sockaddr *)&dst, sizeof(dst)) == 0 &&
	    getsockname(fd, (struct sockaddr *)&me, &len) == 0 && me.ss_family == AF_INET &&
	    ((struct sockaddr_in *)&me)->sin_addr.s_addr != 0)
		ret = lnwk_addr_str((struct sockaddr *)&me, ip, iplen, NULL);
	lnwk_close(fd);
	return ret;
}

int lnwk_connect(int fd, const struct sockaddr *sa, socklen_t len, uint32_t timeout_ms)
{
	int was, ret, err = 0;
	socklen_t elen = sizeof(err);

	if (timeout_ms == 0)
		return connect(fd, sa, len) == 0 ? LOS_OK : LOS_ERR;
	was = lnwk_nonblock(fd, 1);
	if (was < 0)
		return LOS_ERR;
	ret = connect(fd, sa, len);
	if (ret != 0 && lnwk_sock_error(fd, EINPROGRESS) == EINPROGRESS) {
		ret = lnwk_poll_write(fd, timeout_ms > 0x7FFFFFFFu ? -1 : (int)timeout_ms);
		if (ret == 0) {
			ret = LOS_ETIMEDOUT;
			errno = ETIMEDOUT;
		} else if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen) != 0) {
			ret = LOS_ERR;
		} else if (err != 0) {
			errno = err;
			ret = err == ETIMEDOUT ? LOS_ETIMEDOUT : LOS_ERR;
		} else {
			ret = LOS_OK;
		}
	} else if (ret != 0) {
		ret = LOS_ERR;
	}
	if (!was) {
		int e = errno;
		lnwk_nonblock(fd, 0);
		errno = e;
	}
	return ret;
}

int lnwk_connect_to(const char *host, int port, uint32_t timeout_ms)
{
	lnwk_addr_t a[4];
	char ps[8];
	int n, i, fd, ret = LOS_ERR;

	if (port < 0 || port > 65535)
		return LOS_EINVAL;
	snprintf(ps, sizeof(ps), "%d", port);
	n = lnwk_resolve(host, ps, AF_UNSPEC, SOCK_STREAM, 0, a, 4);
	if (n <= 0)
		return n == 0 ? LOS_ENOTFOUND : n;
	for (i = 0; i < n; i++) {
		fd = socket(a[i].addr.ss_family, SOCK_STREAM, 0);
		if (fd < 0)
			continue;
		ret = lnwk_connect(fd, (struct sockaddr *)&a[i].addr, a[i].len, timeout_ms);
		if (ret == LOS_OK)
			return fd;
		lnwk_close(fd);
	}
	return ret;
}

int lnwk_listen(const char *ip, int port, int backlog, int flags, int *bound_port)
{
	lnwk_addr_t a;
	char ps[8];
	int fd, on = 1, n;

	if (port < 0 || port > 65535)
		return LOS_EINVAL;
	snprintf(ps, sizeof(ps), "%d", port);
	n = lnwk_resolve(ip, ps, ip ? AF_UNSPEC : AF_INET, SOCK_STREAM, LNWK_PASSIVE, &a, 1);
	if (n <= 0)
		return n == 0 ? LOS_ENOTFOUND : n;
	fd = socket(a.addr.ss_family, SOCK_STREAM, 0);
	if (fd < 0)
		return LOS_ERR;
	setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
	while (bind(fd, (struct sockaddr *)&a.addr, a.len) != 0) {
		in_port_t *pp = a.addr.ss_family == AF_INET ?
			&((struct sockaddr_in *)&a.addr)->sin_port :
#if LNWK_HAS_IPV6
			&((struct sockaddr_in6 *)&a.addr)->sin6_port;
#else
			NULL;
#endif
		if (!(flags & LNWK_PORT_NEXT) || port == 0 || pp == NULL || ntohs(*pp) >= 65535) {
			lnwk_close(fd);
			return LOS_EBUSY;
		}
		*pp = htons((unsigned short)(ntohs(*pp) + 1));
	}
	if (listen(fd, backlog) != 0) {
		lnwk_close(fd);
		return LOS_ERR;
	}
	if (bound_port != NULL) {
		struct sockaddr_storage b;
		socklen_t blen = sizeof(b);
		if (getsockname(fd, (struct sockaddr *)&b, &blen) != 0 ||
		    lnwk_addr_str((struct sockaddr *)&b, NULL, 0, bound_port) != LOS_OK) {
			lnwk_close(fd);
			return LOS_ERR;
		}
	}
	return fd;
}

static int _poll(int fd, short ev, int timeout_ms)
{
	struct pollfd p;
	int n;

	p.fd = fd;
	p.events = ev;
	p.revents = 0;
	do {
		n = poll(&p, 1, timeout_ms);
	} while (n < 0 && errno == EINTR);
	if (n < 0)
		return LOS_ERR;
	if (n == 0)
		return 0;
	if (p.revents & (POLLERR | POLLNVAL))
		return LOS_ERR;
	if (p.revents & ev)
		return 1;	/* readable data is drained before a hang-up counts */
	if (p.revents & POLLHUP)
		return LOS_ECLOSED;
	return LOS_ERR;
}

int lnwk_poll_read(int fd, int timeout_ms)
{
	return _poll(fd, POLLIN, timeout_ms);
}

int lnwk_poll_write(int fd, int timeout_ms)
{
	return _poll(fd, POLLOUT, timeout_ms);
}

int lnwk_send_all(int fd, const void *buf, size_t len, uint32_t timeout_ms)
{
	const char *p = buf;
	size_t off = 0;
	int e, tmo = timeout_ms > 0x7FFFFFFFu ? -1 : (int)timeout_ms;

	if (len > 0x7FFFFFFFu)
		return LOS_EINVAL;
	while (off < len) {
		ssize_t n = send(fd, p + off, len - off, MSG_NOSIGNAL);
		if (n > 0) {
			off += (size_t)n;
			continue;
		}
		e = n < 0 ? lnwk_sock_error(fd, EAGAIN) : 0;
		if (e == EINTR)
			continue;
		if (e == EAGAIN || e == EWOULDBLOCK) {
			int r = lnwk_poll_write(fd, tmo);
			if (r == 0)
				return LOS_ETIMEDOUT;
			if (r < 0)
				return r;
			continue;
		}
		return (e == EPIPE || e == ECONNRESET) ? LOS_ECLOSED : LOS_ERR;
	}
	return (int)len;
}

int lnwk_recv(int fd, void *buf, size_t max, int timeout_ms)
{
	ssize_t n;
	int r, e;

	if (max > 0x7FFFFFFFu)
		max = 0x7FFFFFFFu;
	if (timeout_ms >= 0) {
		r = lnwk_poll_read(fd, timeout_ms);
		if (r <= 0)
			return r;
	}
	do {
		n = recv(fd, buf, max, 0);
		e = n < 0 ? lnwk_sock_error(fd, EAGAIN) : 0;
	} while (e == EINTR);
	if (n > 0)
		return (int)n;
	if (n == 0)
		return max ? LOS_ECLOSED : 0;
	if (e == EAGAIN || e == EWOULDBLOCK)
		return 0;
	return e == ECONNRESET ? LOS_ECLOSED : LOS_ERR;
}

int lnwk_recv_all(int fd, void *buf, size_t len, uint32_t timeout_ms)
{
	char *p = buf;
	size_t off = 0;
	uint64_t end = los_time_ms() + timeout_ms;

	if (len > 0x7FFFFFFFu)
		return LOS_EINVAL;
	while (off < len) {
		uint64_t now = los_time_ms();
		int r;
		if (now >= end)
			return LOS_ETIMEDOUT;
		r = lnwk_recv(fd, p + off, len - off, (int)(end - now > 0x7FFFFFFF ? 0x7FFFFFFF : end - now));
		if (r < 0)
			return r;
		off += (size_t)r;
	}
	return (int)len;
}

int lnwk_nodelay(int fd)
{
	int on = 1;

	return setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &on, sizeof(on)) == 0 ? LOS_OK : LOS_ERR;
}

int lnwk_keepalive(int fd, int idle_s, int intvl_s, int cnt)
{
	int on = 1;

	if (setsockopt(fd, SOL_SOCKET, SO_KEEPALIVE, &on, sizeof(on)) != 0)
		return LOS_ERR;
#if defined(TCP_KEEPIDLE)
	setsockopt(fd, IPPROTO_TCP, TCP_KEEPIDLE, &idle_s, sizeof(idle_s));
#elif defined(TCP_KEEPALIVE)
	setsockopt(fd, IPPROTO_TCP, TCP_KEEPALIVE, &idle_s, sizeof(idle_s));
#endif
#if defined(TCP_KEEPINTVL)
	setsockopt(fd, IPPROTO_TCP, TCP_KEEPINTVL, &intvl_s, sizeof(intvl_s));
#endif
#if defined(TCP_KEEPCNT)
	setsockopt(fd, IPPROTO_TCP, TCP_KEEPCNT, &cnt, sizeof(cnt));
#endif
	(void)idle_s; (void)intvl_s; (void)cnt;
	return LOS_OK;
}
