/* lnwk.h on Linux (glibc, uClibc): close, fcntl, getifaddrs, getaddrinfo. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <unistd.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <sys/stat.h>
#include <sys/un.h>
#include "lnwk.h"

int lnwk_close(int fd)
{
	if (fd < 0)
		return LOS_EINVAL;
	return close(fd) == 0 ? LOS_OK : LOS_ERR;
}

int lnwk_nonblock(int fd, int on)
{
	int fl = fcntl(fd, F_GETFL, 0), nfl;

	if (fl < 0)
		return LOS_ERR;
	nfl = on ? (fl | O_NONBLOCK) : (fl & ~O_NONBLOCK);
	if (nfl != fl && fcntl(fd, F_SETFL, nfl) != 0)
		return LOS_ERR;
	if (on) {
		int fdf = fcntl(fd, F_GETFD, 0);
		if (fdf < 0 || fcntl(fd, F_SETFD, fdf | FD_CLOEXEC) != 0)
			return LOS_ERR;
	}
	return (fl & O_NONBLOCK) ? 1 : 0;
}

int lnwk_sock_error(int fd, int passing)
{
	(void)fd;
	(void)passing;
	return errno;
}

static int _link_local6(const struct sockaddr_in6 *a)
{
	return a->sin6_addr.s6_addr[0] == 0xfe && (a->sin6_addr.s6_addr[1] & 0xc0) == 0x80;
}

int lnwk_local_addrs(int family, lnwk_addr_t *out, int max)
{
	struct ifaddrs *list, *ifa;
	int n = 0;

	if (out == NULL || max < 0)
		return LOS_EINVAL;
	if (getifaddrs(&list) != 0)
		return errno == ENOMEM ? LOS_ENOMEM : LOS_ERR;
	for (ifa = list; ifa != NULL && n < max; ifa = ifa->ifa_next) {
		const struct sockaddr *sa = ifa->ifa_addr;
		socklen_t len;

		if (sa == NULL || !(ifa->ifa_flags & IFF_UP) || (ifa->ifa_flags & IFF_LOOPBACK))
			continue;
		if (family != AF_UNSPEC && sa->sa_family != family)
			continue;
		if (sa->sa_family == AF_INET)
			len = sizeof(struct sockaddr_in);
		else if (sa->sa_family == AF_INET6 && !_link_local6((const struct sockaddr_in6 *)sa))
			len = sizeof(struct sockaddr_in6);
		else
			continue;
		memset(&out[n], 0, sizeof(out[n]));
		memcpy(&out[n].addr, sa, len);
		out[n].len = len;
		n++;
	}
	freeifaddrs(list);
	return n;
}

int lnwk_resolve(const char *host, const char *port, int family, int socktype,
		int flags, lnwk_addr_t *out, int max)
{
	struct addrinfo hints, *list = NULL, *ai;
	int n = 0, rc;

	if (out == NULL || max < 0)
		return LOS_EINVAL;
	memset(&hints, 0, sizeof(hints));
	hints.ai_family = family;
	hints.ai_socktype = socktype;
	if (flags & LNWK_NUMERIC)
		hints.ai_flags |= AI_NUMERICHOST;
	if (flags & LNWK_PASSIVE)
		hints.ai_flags |= AI_PASSIVE;
	if (port != NULL)
		hints.ai_flags |= AI_NUMERICSERV;
	rc = getaddrinfo(host, port, &hints, &list);
	if (rc != 0) {
		if (rc == EAI_AGAIN)
			return LOS_EAGAIN;
		if (rc == EAI_MEMORY)
			return LOS_ENOMEM;
		if (rc == EAI_SYSTEM && errno == ENOMEM)
			return LOS_ENOMEM;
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
	freeaddrinfo(list);
	return n;
}

int lnwk_buffers(int fd, int rcvbuf, int sndbuf)
{
	if (rcvbuf > 0 && setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &rcvbuf, sizeof(rcvbuf)) != 0)
		return LOS_ERR;
	if (sndbuf > 0 && setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &sndbuf, sizeof(sndbuf)) != 0)
		return LOS_ERR;
	return LOS_OK;
}

/* ---- local IPC: unix socket ---- */

static int _unix_addr(const char *path, struct sockaddr_un *a)
{
	if (path == NULL || strlen(path) >= sizeof(a->sun_path))
		return LOS_EINVAL;
	memset(a, 0, sizeof(*a));
	a->sun_family = AF_UNIX;
	strcpy(a->sun_path, path);
	return LOS_OK;
}

int lnwk_ipc_listen(const char *path, int backlog)
{
	struct sockaddr_un a;
	int fd;

	if (_unix_addr(path, &a) != LOS_OK)
		return LOS_EINVAL;
	fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
	if (fd < 0)
		return LOS_ERR;
	if (bind(fd, (struct sockaddr *)&a, sizeof(a)) != 0 || listen(fd, backlog) != 0) {
		close(fd);
		return LOS_ERR;
	}
	return fd;
}

int lnwk_ipc_connect(const char *path)
{
	struct sockaddr_un a;
	int fd;

	if (_unix_addr(path, &a) != LOS_OK)
		return LOS_EINVAL;
	fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
	if (fd < 0)
		return LOS_ERR;
	if (connect(fd, (struct sockaddr *)&a, sizeof(a)) != 0) {
		int e = errno;
		close(fd);
		return e == ENOENT || e == ECONNREFUSED ? LOS_ENOTFOUND : LOS_ERR;
	}
	return fd;
}

int lnwk_ipc_cleanup(const char *path)
{
	struct stat st;
	int fd;

	if (path == NULL)
		return LOS_EINVAL;
	if (lstat(path, &st) != 0)
		return LOS_OK;			/* nothing there */
	if (!S_ISSOCK(st.st_mode))
		return LOS_EINVAL;		/* never remove a file that is not a socket */
	fd = lnwk_ipc_connect(path);
	if (fd >= 0) {
		close(fd);
		return LOS_EBUSY;		/* a live listener owns it */
	}
	return unlink(path) == 0 ? LOS_OK : LOS_ERR;
}
