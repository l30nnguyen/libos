/*
 * lnwk.h - network layer of libos: only what differs between the Linux
 * network stack and lwIP. Everything else (socket, bind, connect, send/recv,
 * sendto/recvfrom, setsockopt, poll, inet_ntop/inet_pton) is the BSD socket
 * API, used directly for speed; lnwk_port.h brings in its headers.
 *
 * Results are a count or LOS_OK (0), or a negative LOS_E* code (los.h).
 */
#ifndef LNWK_H
#define LNWK_H

#include <stddef.h>
#include "los.h"
#include "lnwk_port.h"

#ifdef __cplusplus
extern "C" {
#endif

/* LNWK_HAS_IPV6 (lnwk_port.h) is 1 when the stack has IPv6. */
#ifndef LNWK_HAS_IPV6
#define LNWK_HAS_IPV6	0
#endif

/* ---- sockets ----
 * On lwIP, sockets and files can be separate descriptor spaces: close and
 * set non-blocking with these. */
int lnwk_close(int fd);
/* Sets (on != 0) or clears O_NONBLOCK; also FD_CLOEXEC where it exists.
 * Returns the previous state (0 or 1). */
int lnwk_nonblock(int fd, int on);
/* Why a socket call on fd just failed: use it instead of errno after a call
 * returns -1. On lwIP errno can be one variable shared by every task, so
 * another task may have changed it; the socket's pending error (SO_ERROR)
 * is asked instead. lwIP records only lasting errors there (reset, refused,
 * ...); with none recorded the failure was a passing one and `passing` is
 * returned (EAGAIN after send/recv, EINPROGRESS after connect). Linux:
 * errno. */
int lnwk_sock_error(int fd, int passing);

/* ---- addresses ---- */

#define LNWK_ADDR_MAX	16

/* A socket address: an interface address or a lookup result. */
typedef struct {
	struct sockaddr_storage addr;	/* AF_INET or AF_INET6 */
	socklen_t len;
} lnwk_addr_t;

/* Lists local interface addresses: up, not loopback, no link-local IPv6.
 * family: AF_UNSPEC, AF_INET or AF_INET6. Returns the number written to out
 * (at most max). Port 0. */
int lnwk_local_addrs(int family, lnwk_addr_t *out, int max);

#define LNWK_NUMERIC	0x01	/* host is a numeric address: no DNS */
#define LNWK_PASSIVE	0x02	/* host NULL means the wildcard address
				   (without it: loopback) */

/* Resolves host and port (decimal string, or NULL for port 0) for socktype
 * (SOCK_STREAM or SOCK_DGRAM), in resolver order. family: AF_UNSPEC,
 * AF_INET or AF_INET6. May block on DNS. Returns the number written to out
 * (at most max), or LOS_EAGAIN (temporary DNS failure, try later),
 * LOS_ENOMEM, LOS_ENOTFOUND (the name does not resolve), LOS_EINVAL. */
int lnwk_resolve(const char *host, const char *port, int family, int socktype,
		int flags, lnwk_addr_t *out, int max);

/* Numeric address and port of a socket address ("1.2.3.4", "::1").
 * ip / port may be NULL. */
int lnwk_addr_str(const struct sockaddr *sa, char *ip, size_t iplen, int *port);

/* The local IPv4 address the default route uses (no packet is sent). */
int lnwk_route_ip(char *ip, size_t iplen);

/* ---- connect / listen ---- */

/* connect() that gives up after timeout_ms (0 = plain connect). The
 * socket's blocking mode is kept. LOS_ETIMEDOUT, or LOS_ERR (errno says
 * why). */
int lnwk_connect(int fd, const struct sockaddr *sa, socklen_t len, uint32_t timeout_ms);

/* Resolves host, opens a TCP socket and connects it. The socket, or a
 * negative LOS_E*. */
int lnwk_connect_to(const char *host, int port, uint32_t timeout_ms);

#define LNWK_PORT_NEXT	0x01	/* port taken: try the next ones */

/* TCP socket bound to ip:port (ip NULL = any address, port 0 = any port),
 * with SO_REUSEADDR, listening. *bound_port (may be NULL) gets the port.
 * The socket, or a negative LOS_E*. */
int lnwk_listen(const char *ip, int port, int backlog, int flags, int *bound_port);

/* ---- data ---- */

/* 1 when fd is readable / writable within timeout_ms, 0 on timeout,
 * LOS_ECLOSED when the peer hung up (and nothing is left to read), LOS_ERR
 * on a socket error. timeout_ms -1 waits for ever. */
int lnwk_poll_read(int fd, int timeout_ms);
int lnwk_poll_write(int fd, int timeout_ms);

/* Sends all len bytes, waiting while the send buffer is full, up to
 * timeout_ms without progress. No SIGPIPE. Bytes sent (len), or a negative
 * LOS_E* (LOS_ETIMEDOUT, LOS_ECLOSED, LOS_ERR). */
int lnwk_send_all(int fd, const void *buf, size_t len, uint32_t timeout_ms);

/* Receives up to max bytes, waiting at most timeout_ms (-1 = for ever).
 * Bytes received, 0 on timeout, LOS_ECLOSED, or LOS_ERR. */
int lnwk_recv(int fd, void *buf, size_t max, int timeout_ms);

/* Receives exactly len bytes within timeout_ms in total. len, or a
 * negative LOS_E* (LOS_ETIMEDOUT, LOS_ECLOSED, LOS_ERR). */
int lnwk_recv_all(int fd, void *buf, size_t len, uint32_t timeout_ms);

/* ---- options (best effort where the stack lacks one) ---- */

int lnwk_nodelay(int fd);
/* SO_KEEPALIVE, first probe after idle_s, then every intvl_s, dead after
 * cnt probes. */
int lnwk_keepalive(int fd, int idle_s, int intvl_s, int cnt);
/* Socket buffer sizes; 0 keeps one. lwIP sizes them at build time: no-op. */
int lnwk_buffers(int fd, int rcvbuf, int sndbuf);

/* ---- local IPC ----
 * A stream connection between threads or processes on this device, named by
 * a path. Linux: a unix socket at path. lwIP (no AF_UNIX): TCP on
 * 127.0.0.1, at a port derived from the path. */
int lnwk_ipc_listen(const char *path, int backlog);	/* socket, or negative */
int lnwk_ipc_connect(const char *path);			/* socket, or negative */
/* Removes a stale socket file left by a process that died (Linux). To tell,
 * it connects once: a live listener gets a connection that closes at once,
 * and the file is kept (LOS_EBUSY). */
int lnwk_ipc_cleanup(const char *path);

#ifdef __cplusplus
}
#endif

#endif
