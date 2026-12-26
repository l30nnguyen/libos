/* Conformance test for a los.h port. Linux: build and run (make test).
 * RTOS: build with -DLOS_TEST_NO_MAIN and call los_test_run() from a task;
 * it returns the number of failed checks and prints each failure. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "los.h"
#if LOS_WAKE_RELIABLE
#include <poll.h>
#endif

static int s_fail;

#define CHECK(c) do { if (!(c)) { s_fail++; printf("los_test: FAIL %s:%d %s\n", __FILE__, __LINE__, #c); } } while (0)

static volatile int s_counter;
static los_mutex_t s_mutex = LOS_MUTEX_INITIALIZER;	/* static init, created on first lock */

static void _worker(los_thread_t *th, int argc, void *argv[])
{
	volatile int *ran = argv[0];

	(void)argc;
	*ran = los_thread_is_self(th) ? 1 : -1;
	while (!los_thread_stopping(th))
		los_thread_sleep_ms(th, 60000);	/* stop must wake this */
}

static void _adder(los_thread_t *th, int argc, void *argv[])
{
	int i;

	(void)th; (void)argc; (void)argv;
	for (i = 0; i < 10000; i++) {
		los_mutex_lock(&s_mutex);
		s_counter++;
		los_mutex_unlock(&s_mutex);
		los_atomic_fetch_add_int((volatile int *)argv[0], 1);
	}
}

static void _self_stop(los_thread_t *th, int argc, void *argv[])
{
	los_thread_t **me = argv[0];

	(void)argc;
	while (*me == NULL)
		los_sleep_ms(1);
	los_thread_stop(me);		/* marks itself, freed on return */
	*(volatile int *)argv[1] = los_thread_stopping(th);
}

static void _holder(los_thread_t *th, int argc, void *argv[])
{
	los_mutex_t *m = argv[0];

	(void)argc;
	los_mutex_lock(m);
	*(volatile int *)argv[1] = 1;
	while (!los_thread_stopping(th))
		los_thread_sleep_ms(th, 1000);
	los_mutex_unlock(m);
}

static int s_allocs;
static void *_test_calloc(size_t n, size_t s) { s_allocs++; return calloc(n, s); }
static void _test_free(void *p) { s_allocs--; free(p); }

int los_test_run(void)
{
	static const los_alloc_t alloc = { _test_calloc, _test_free };
	volatile int ran = 0, atom = 0, flag = 0;
	void *argv[2];
	los_thread_t *th, *t2;
	los_mutex_t m;
	uint64_t t0, t1, u0;
	unsigned char rnd[64], zero[64];
	unsigned bits = 0;
	int fds[2], i;

	s_fail = 0;
	s_counter = 0;
	CHECK(LOS_API_COMPATIBLE());

	/* time */
	t0 = los_time_ms();
	u0 = los_time_us();
	los_sleep_ms(50);
	t1 = los_time_ms();
	CHECK(t1 - t0 >= 45 && t1 - t0 < 500);
	CHECK(los_time_us() - u0 >= 45000);

	/* thread: create, is_self, stop wakes a long sleep, allocator used */
	argv[0] = (void *)&ran;
	th = los_thread_create("los_t1", 8192, LOS_THREAD_PRIO_DEFAULT, _worker, 1, argv, &alloc);
	CHECK(th != NULL);
	CHECK(s_allocs == 1);
	while (ran == 0)
		los_sleep_ms(1);
	CHECK(ran == 1);
	CHECK(!los_thread_is_self(th));
	CHECK(!los_thread_stopping(th));
	t0 = los_time_ms();
	los_thread_stop(&th);
	CHECK(th == NULL);
	CHECK(los_time_ms() - t0 < 1000);
	CHECK(s_allocs == 0);
	los_thread_stop(&th);		/* NULL is fine */
	CHECK(los_thread_stopping(NULL));
	CHECK(los_thread_create("bad", 0, 0, NULL, 0, NULL, NULL) == NULL);
	CHECK(los_thread_create("bad", 0, 0, _worker, LOS_THREAD_MAX_ARGS + 1, argv, NULL) == NULL);

	/* thread stopping itself */
	t2 = NULL;
	argv[0] = &t2;
	argv[1] = (void *)&flag;
	th = los_thread_create("los_self", 8192, 0, _self_stop, 2, argv, &alloc);
	CHECK(th != NULL);
	t2 = th;
	for (i = 0; i < 1000 && (flag == 0 || s_allocs != 0); i++)
		los_sleep_ms(2);
	CHECK(flag == 1);
	CHECK(t2 == NULL);
	CHECK(s_allocs == 0);

	/* mutex + atomics under contention */
	argv[0] = (void *)&atom;
	th = los_thread_create("los_a1", 8192, 0, _adder, 1, argv, NULL);
	t2 = los_thread_create("los_a2", 8192, 0, _adder, 1, argv, NULL);
	CHECK(th && t2);
	los_thread_stop(&th);
	los_thread_stop(&t2);
	CHECK(s_counter == 20000);
	CHECK(atom == 20000);
	atom = 5;
	CHECK(los_atomic_cas_int(&atom, 5, 7) && atom == 7);
	CHECK(!los_atomic_cas_int(&atom, 5, 9) && atom == 7);
	CHECK(los_atomic_fetch_add_int(&atom, -2) == 7 && atom == 5);

	/* recursive mutex */
	CHECK(los_mutex_init(&m, 1) == LOS_OK);
	CHECK(los_mutex_lock(&m) == LOS_OK);
	CHECK(los_mutex_lock(&m) == LOS_OK);
	CHECK(los_mutex_trylock(&m) == LOS_OK);
	CHECK(los_mutex_unlock(&m) == LOS_OK);
	CHECK(los_mutex_unlock(&m) == LOS_OK);
	CHECK(los_mutex_unlock(&m) == LOS_OK);
	CHECK(los_mutex_destroy(&m) == LOS_OK);

	/* busy / timeout while another thread holds it */
	CHECK(los_mutex_init(&m, 0) == LOS_OK);
	flag = 0;
	argv[0] = &m;
	argv[1] = (void *)&flag;
	th = los_thread_create("los_hold", 8192, 0, _holder, 2, argv, NULL);
	while (!flag)
		los_sleep_ms(1);
	CHECK(los_mutex_trylock(&m) == LOS_EBUSY);
	t0 = los_time_ms();
	CHECK(los_mutex_timedlock(&m, 100) == LOS_ETIMEDOUT);
	t1 = los_time_ms() - t0;
	CHECK(t1 >= 90 && t1 < 1000);
	los_thread_stop(&th);
	CHECK(los_mutex_timedlock(&m, 100) == LOS_OK);
	CHECK(los_mutex_unlock(&m) == LOS_OK);
	CHECK(los_mutex_destroy(&m) == LOS_OK);

	/* random */
	memset(rnd, 0, sizeof(rnd));
	memset(zero, 0, sizeof(zero));
	CHECK(los_random(rnd, sizeof(rnd)) == LOS_OK);
	CHECK(memcmp(rnd, zero, sizeof(rnd)) != 0);
	i = los_random_entropy_bits(&bits);
	CHECK(i == LOS_OK || i == LOS_ERR);

	/* wake channel */
	CHECK(los_wake_open(fds) == LOS_OK);
	CHECK(los_wake_signal(fds[1]) == 1);
#if LOS_WAKE_RELIABLE
	{
		struct pollfd p = { fds[0], POLLIN, 0 };
		CHECK(poll(&p, 1, 1000) == 1);
		los_wake_drain(fds[0]);
		CHECK(poll(&p, 1, 0) == 0);
		for (i = 0; i < 100000; i++)	/* a full pipe still counts as woken */
			if (los_wake_signal(fds[1]) != 1)
				break;
		CHECK(i == 100000);
	}
#endif
	los_wake_drain(fds[0]);
	los_wake_close(fds);
	CHECK(fds[0] == -1 && fds[1] == -1);
	CHECK(los_wake_signal(-1) == 0);

	printf("los_test: %s (%d failed)\n", s_fail ? "FAILED" : "PASS", s_fail);
	return s_fail;
}

#ifndef LOS_TEST_NO_MAIN
int main(void)
{
	return los_test_run() ? 1 : 0;
}
#endif
