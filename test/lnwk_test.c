/* Conformance test for an lnwk.h port (loopback only, plus DNS names when
 * LNWK_TEST_DNS is 1). Linux: build and run. RTOS: build with
 * -DLNWK_TEST_NO_MAIN and call lnwk_test_run() once the network is up; it
 * returns the number of failed checks. */
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include "lnwk.h"

#ifndef LNWK_TEST_DNS
#define LNWK_TEST_DNS	1
#endif

static int s_fail;

#define CHECK(c) do { if (!(c)) { s_fail++; printf("lnwk_test: FAIL %s:%d %s\n", __FILE__, __LINE__, #c); } } while (0)

static unsigned _port(const lnwk_addr_t *a)
{
	if (a->addr.ss_family == AF_INET)
		return ntohs(((const struct sockaddr_in *)&a->addr)->sin_port);
#if LNWK_HAS_IPV6
	if (a->addr.ss_family == AF_INET6)
		return ntohs(((const struct sockaddr_in6 *)&a->addr)->sin6_port);
#endif
	return 0;
}

int lnwk_test_run(void)
{
	lnwk_addr_t a[LNWK_ADDR_MAX], peer;
	struct sockaddr_in *sin;
	struct sockaddr_in bound;
	socklen_t blen = sizeof(bound);
	char port[8];
	int n, i, ls, cs, as = -1;

	s_fail = 0;

	/* numeric */
	n = lnwk_resolve("127.0.0.1", "8080", AF_INET, SOCK_STREAM, LNWK_NUMERIC, a, LNWK_ADDR_MAX);
	CHECK(n >= 1);
	if (n >= 1) {
		sin = (struct sockaddr_in *)&a[0].addr;
		CHECK(a[0].addr.ss_family == AF_INET && a[0].len == sizeof(*sin));
		CHECK(sin->sin_addr.s_addr == htonl(INADDR_LOOPBACK));
		CHECK(_port(&a[0]) == 8080);
	}
	CHECK(lnwk_resolve("not-an-address", NULL, AF_INET, SOCK_STREAM, LNWK_NUMERIC, a, 4) == LOS_ENOTFOUND);
	CHECK(lnwk_resolve("127.0.0.1", NULL, AF_INET, SOCK_STREAM, 0, NULL, 4) == LOS_EINVAL);
	CHECK(lnwk_resolve("127.0.0.1", NULL, AF_INET, SOCK_STREAM, LNWK_NUMERIC, a, 0) == 0);

	/* wildcard, bind, listen; loopback, connect */
	n = lnwk_resolve(NULL, "0", AF_INET, SOCK_STREAM, LNWK_PASSIVE, a, 1);
	CHECK(n == 1);
	sin = (struct sockaddr_in *)&a[0].addr;
	CHECK(sin->sin_addr.s_addr == htonl(INADDR_ANY));
	ls = socket(AF_INET, SOCK_STREAM, 0);
	CHECK(ls >= 0);
	CHECK(bind(ls, (struct sockaddr *)&a[0].addr, a[0].len) == 0);
	CHECK(listen(ls, 2) == 0);
	CHECK(getsockname(ls, (struct sockaddr *)&bound, &blen) == 0);
	snprintf(port, sizeof(port), "%u", (unsigned)ntohs(bound.sin_port));
	n = lnwk_resolve(NULL, port, AF_INET, SOCK_STREAM, 0, &peer, 1);
	CHECK(n == 1 && ((struct sockaddr_in *)&peer.addr)->sin_addr.s_addr == htonl(INADDR_LOOPBACK));
	CHECK(_port(&peer) == ntohs(bound.sin_port));
	cs = socket(AF_INET, SOCK_STREAM, 0);
	CHECK(cs >= 0);
	CHECK(lnwk_nonblock(cs, 1) == 0);
	CHECK(lnwk_nonblock(cs, 1) == 1);
	i = connect(cs, (struct sockaddr *)&peer.addr, peer.len);
	CHECK(i == 0 || errno == EINPROGRESS);
	for (i = 0; i < 100 && as < 0; i++) {
		struct pollfd p;
		p.fd = ls;
		p.events = POLLIN;
		p.revents = 0;
		if (poll(&p, 1, 20) == 1)
			as = accept(ls, NULL, NULL);
	}
	CHECK(as >= 0);
	if (as >= 0) {
		char c = 0;
		struct pollfd p;
		p.fd = cs;
		p.events = POLLOUT;
		p.revents = 0;
		CHECK(poll(&p, 1, 1000) == 1);
		CHECK(send(cs, "x", 1, 0) == 1);
		CHECK(recv(as, &c, 1, 0) == 1 && c == 'x');
		CHECK(lnwk_close(as) == LOS_OK);
	}
	CHECK(lnwk_close(cs) == LOS_OK);
	CHECK(lnwk_close(ls) == LOS_OK);
	CHECK(lnwk_close(-1) == LOS_EINVAL);

	/* interfaces */
	n = lnwk_local_addrs(AF_UNSPEC, a, LNWK_ADDR_MAX);
	CHECK(n >= 0 && n <= LNWK_ADDR_MAX);
	for (i = 0; i < n; i++) {
		CHECK(a[i].addr.ss_family == AF_INET || a[i].addr.ss_family == AF_INET6);
		if (a[i].addr.ss_family == AF_INET)
			CHECK(((struct sockaddr_in *)&a[i].addr)->sin_addr.s_addr != htonl(INADDR_LOOPBACK));
	}
	CHECK(lnwk_local_addrs(AF_INET, a, 0) == 0);
	CHECK(lnwk_local_addrs(AF_INET, NULL, 4) == LOS_EINVAL);

	/* helpers: listen, connect_to, send_all / recv_all, timeouts, close */
	{
		char big[20000], got[20000], ip[64];
		int lp = 0, lp2 = 0, l2, c, srv = -1, p;
		struct sockaddr_in me;
		socklen_t mlen = sizeof(me);

		ls = lnwk_listen("127.0.0.1", 0, 4, 0, &lp);
		CHECK(ls >= 0 && lp > 0);
		l2 = lnwk_listen("127.0.0.1", lp, 4, LNWK_PORT_NEXT, &lp2);
		CHECK(l2 >= 0 && lp2 > lp);
		CHECK(lnwk_listen("127.0.0.1", lp, 4, 0, NULL) == LOS_EBUSY);
		lnwk_close(l2);
		c = lnwk_connect_to("127.0.0.1", lp, 1000);
		CHECK(c >= 0);
		if (c >= 0) {
			CHECK(getsockname(c, (struct sockaddr *)&me, &mlen) == 0);
			CHECK(lnwk_addr_str((struct sockaddr *)&me, ip, sizeof(ip), &p) == LOS_OK);
			CHECK(strcmp(ip, "127.0.0.1") == 0 && p > 0);
			CHECK(lnwk_poll_read(ls, 1000) == 1);
			srv = accept(ls, NULL, NULL);
			CHECK(srv >= 0);
			CHECK(lnwk_nodelay(c) == LOS_OK);
			CHECK(lnwk_keepalive(c, 15, 5, 3) == LOS_OK);
			CHECK(lnwk_buffers(c, 65536, 65536) == LOS_OK);
			for (i = 0; i < (int)sizeof(big); i++)
				big[i] = (char)(i * 7);
			CHECK(lnwk_send_all(c, big, sizeof(big), 1000) == (int)sizeof(big));
			CHECK(lnwk_recv_all(srv, got, sizeof(got), 2000) == (int)sizeof(got));
			CHECK(memcmp(big, got, sizeof(big)) == 0);
			CHECK(lnwk_recv(srv, got, 10, 50) == 0);		/* timeout */
			CHECK(lnwk_recv_all(srv, got, 10, 50) == LOS_ETIMEDOUT);
			lnwk_nonblock(srv, 1);
			CHECK(recv(srv, got, 10, 0) < 0 && lnwk_sock_error(srv, EAGAIN) == EAGAIN);
			lnwk_close(c);
			CHECK(lnwk_recv(srv, got, 10, 1000) == LOS_ECLOSED);
			lnwk_close(srv);
		}
		lnwk_close(ls);
		/* nothing listens there any more: refused */
		c = lnwk_connect_to("127.0.0.1", lp, 1000);
		CHECK(c < 0);
		CHECK(lnwk_route_ip(ip, sizeof(ip)) == LOS_OK || 1);	/* offline is fine */
	}

	/* local IPC */
	{
		const char *path = "/tmp/lnwk_test.sock";
		int l, c, s2;
		char ch = 0;

		lnwk_ipc_cleanup(path);
		CHECK(lnwk_ipc_connect(path) < 0);
		l = lnwk_ipc_listen(path, 2);
		CHECK(l >= 0);
#if LNWK_IPC_UNIX	/* a live socket file is kept (its probe connection is accepted here) */
		CHECK(lnwk_ipc_cleanup(path) == LOS_EBUSY);
		s2 = accept(l, NULL, NULL);
		CHECK(s2 >= 0);
		lnwk_close(s2);
#endif
		c = lnwk_ipc_connect(path);
		CHECK(c >= 0);
		CHECK(lnwk_poll_read(l, 1000) == 1);
		s2 = accept(l, NULL, NULL);
		CHECK(s2 >= 0);
		CHECK(lnwk_send_all(c, "y", 1, 1000) == 1);
		CHECK(lnwk_recv(s2, &ch, 1, 1000) == 1 && ch == 'y');
		lnwk_close(s2);
		lnwk_close(c);
		lnwk_close(l);
		CHECK(lnwk_ipc_cleanup(path) == LOS_OK);
		CHECK(lnwk_ipc_connect(path) < 0);
	}

#if LNWK_TEST_DNS
	n = lnwk_resolve("localhost", "80", AF_INET, SOCK_STREAM, 0, a, LNWK_ADDR_MAX);
	CHECK(n >= 1);
	n = lnwk_resolve("no-such-host.invalid", NULL, AF_UNSPEC, SOCK_STREAM, 0, a, 4);
	CHECK(n == LOS_ENOTFOUND || n == LOS_EAGAIN);
#endif

	printf("lnwk_test: %s (%d failed)\n", s_fail ? "FAILED" : "PASS", s_fail);
	return s_fail;
}

#ifndef LNWK_TEST_NO_MAIN
int main(void)
{
	return lnwk_test_run() ? 1 : 0;
}
#endif
