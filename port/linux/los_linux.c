/* los.h on Linux (glibc, uClibc): pthread, CLOCK_MONOTONIC, /dev/urandom. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/prctl.h>
#include "los.h"

unsigned los_api_version(void)
{
	return LOS_API_VERSION;
}

/* ---- thread ---- */

struct los_thread {
	pthread_t tid;
	pthread_mutex_t lock;
	pthread_cond_t wake;
	volatile int stop;
	int self_free;	/* stopped from its own thread: free on return */
	void (*free)(void *ptr);
	los_thread_fn fn;
	int argc;
	void *argv[LOS_THREAD_MAX_ARGS];
	char name[16];
};

static void _deadline(struct timespec *ts, clockid_t clk, uint32_t ms)
{
	clock_gettime(clk, ts);
	ts->tv_sec += (time_t)(ms / 1000u);
	ts->tv_nsec += (long)(ms % 1000u) * 1000000L;
	if (ts->tv_nsec >= 1000000000L) {
		ts->tv_sec++;
		ts->tv_nsec -= 1000000000L;
	}
}

static void _thread_free(los_thread_t *th)
{
	pthread_cond_destroy(&th->wake);
	pthread_mutex_destroy(&th->lock);
	th->free(th);
}

static void *_thread_main(void *arg)
{
	los_thread_t *th = arg;
	int self_free;

	prctl(PR_SET_NAME, th->name);
	th->fn(th, th->argc, th->argv);
	pthread_mutex_lock(&th->lock);
	self_free = th->self_free;
	pthread_mutex_unlock(&th->lock);
	if (self_free)
		_thread_free(th);
	return NULL;
}

los_thread_t *los_thread_create(const char *name, size_t stack_size, int prio,
		los_thread_fn fn, int argc, void *argv[], const los_alloc_t *alloc)
{
	los_thread_t *th;
	pthread_attr_t attr;
	pthread_condattr_t cattr;
	int ret;

	(void)prio;
	if (fn == NULL || argc < 0 || argc > LOS_THREAD_MAX_ARGS || (argc > 0 && argv == NULL))
		return NULL;
	th = alloc ? alloc->calloc(1, sizeof(*th)) : calloc(1, sizeof(*th));
	if (th == NULL)
		return NULL;
	th->free = alloc ? alloc->free : free;
	th->fn = fn;
	th->argc = argc;
	if (argc > 0)
		memcpy(th->argv, argv, sizeof(void *) * (size_t)argc);
	snprintf(th->name, sizeof(th->name), "%s", name ? name : "los_thread");
	pthread_mutex_init(&th->lock, NULL);
	pthread_condattr_init(&cattr);
	pthread_condattr_setclock(&cattr, CLOCK_MONOTONIC);
	pthread_cond_init(&th->wake, &cattr);
	pthread_condattr_destroy(&cattr);

	pthread_attr_init(&attr);
	if (stack_size > 0)
		pthread_attr_setstacksize(&attr, stack_size < (size_t)PTHREAD_STACK_MIN ? (size_t)PTHREAD_STACK_MIN : stack_size);
	ret = pthread_create(&th->tid, &attr, _thread_main, th);
	pthread_attr_destroy(&attr);
	if (ret != 0) {
		_thread_free(th);
		return NULL;
	}
	return th;
}

void los_thread_stop(los_thread_t **pth)
{
	static pthread_mutex_t take = PTHREAD_MUTEX_INITIALIZER;
	los_thread_t *th;

	if (pth == NULL)
		return;
	/* a thread may stop itself while another thread stops it: only the
	 * caller that takes the handle handles it, the other returns */
	pthread_mutex_lock(&take);
	th = *pth;
	*pth = NULL;
	pthread_mutex_unlock(&take);
	if (th == NULL)
		return;
	pthread_mutex_lock(&th->lock);
	th->stop = 1;
	pthread_cond_broadcast(&th->wake);
	if (pthread_equal(th->tid, pthread_self())) {
		/* cannot join itself: the thread frees its object on return */
		th->self_free = 1;
		pthread_mutex_unlock(&th->lock);
		pthread_detach(th->tid);
		return;
	}
	pthread_mutex_unlock(&th->lock);
	pthread_join(th->tid, NULL);
	_thread_free(th);
}

int los_thread_stopping(los_thread_t *th)
{
	return th == NULL || th->stop;
}

void los_thread_sleep_ms(los_thread_t *th, uint32_t ms)
{
	struct timespec ts;

	if (th == NULL) {
		los_sleep_ms(ms);
		return;
	}
	_deadline(&ts, CLOCK_MONOTONIC, ms);
	pthread_mutex_lock(&th->lock);
	while (!th->stop) {
		if (pthread_cond_timedwait(&th->wake, &th->lock, &ts) == ETIMEDOUT)
			break;
	}
	pthread_mutex_unlock(&th->lock);
}

int los_thread_is_self(los_thread_t *th)
{
	return th != NULL && pthread_equal(th->tid, pthread_self());
}

void los_thread_set_name(los_thread_t *th, const char *name)
{
	if (th == NULL || name == NULL)
		return;
	snprintf(th->name, sizeof(th->name), "%s", name);
	prctl(PR_SET_NAME, th->name);
}

/* ---- mutex ---- */

static int _err(int e)
{
	if (e == 0)
		return LOS_OK;
	if (e == ETIMEDOUT)
		return LOS_ETIMEDOUT;
	if (e == EBUSY)
		return LOS_EBUSY;
	if (e == ENOMEM || e == EAGAIN)
		return LOS_ENOMEM;
	if (e == EINVAL)
		return LOS_EINVAL;
	return LOS_ERR;
}

int los_mutex_init(los_mutex_t *m, int recursive)
{
	pthread_mutexattr_t attr;
	int ret;

	pthread_mutexattr_init(&attr);
	pthread_mutexattr_settype(&attr, recursive ? PTHREAD_MUTEX_RECURSIVE : PTHREAD_MUTEX_ERRORCHECK);
	ret = pthread_mutex_init(m, &attr);
	pthread_mutexattr_destroy(&attr);
	return _err(ret);
}

int los_mutex_destroy(los_mutex_t *m)
{
	return _err(pthread_mutex_destroy(m));
}

int los_mutex_lock(los_mutex_t *m)
{
	return _err(pthread_mutex_lock(m));
}

int los_mutex_trylock(los_mutex_t *m)
{
	return _err(pthread_mutex_trylock(m));
}

int los_mutex_timedlock(los_mutex_t *m, uint32_t ms)
{
	struct timespec ts;

	/* pthread_mutex_timedlock only takes CLOCK_REALTIME */
	_deadline(&ts, CLOCK_REALTIME, ms);
	return _err(pthread_mutex_timedlock(m, &ts));
}

int los_mutex_unlock(los_mutex_t *m)
{
	return _err(pthread_mutex_unlock(m));
}

/* ---- time ---- */

uint64_t los_time_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}

uint64_t los_time_us(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000000u + (uint64_t)ts.tv_nsec / 1000u;
}

void los_sleep_ms(uint32_t ms)
{
	struct timespec ts;

	ts.tv_sec = (time_t)(ms / 1000u);
	ts.tv_nsec = (long)(ms % 1000u) * 1000000L;
	while (nanosleep(&ts, &ts) != 0 && errno == EINTR)
		;
}

/* ---- random ---- */

int los_random(void *buf, size_t len)
{
	unsigned char *p = buf;
	size_t off = 0;
	int fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);

	if (fd < 0)
		return LOS_ERR;
	while (off < len) {
		ssize_t n = read(fd, p + off, len - off);
		if (n > 0)
			off += (size_t)n;
		else if (n < 0 && errno == EINTR)
			continue;
		else
			break;
	}
	close(fd);
	return off == len ? LOS_OK : LOS_ERR;
}

int los_random_entropy_bits(unsigned *bits)
{
	FILE *f = fopen("/proc/sys/kernel/random/entropy_avail", "r");
	unsigned v = 0;
	int ok;

	if (f == NULL)
		return LOS_ERR;
	ok = fscanf(f, "%u", &v) == 1;
	fclose(f);
	if (!ok)
		return LOS_ERR;
	if (bits != NULL)
		*bits = v;
	return LOS_OK;
}

/* ---- wake channel: a pipe ---- */

static int _nonblock_cloexec(int fd)
{
	int fl = fcntl(fd, F_GETFL, 0);
	int fd_fl = fcntl(fd, F_GETFD, 0);

	return fl >= 0 && fd_fl >= 0 && fcntl(fd, F_SETFL, fl | O_NONBLOCK) == 0 &&
		fcntl(fd, F_SETFD, fd_fl | FD_CLOEXEC) == 0;
}

int los_wake_open(int fds[2])
{
	if (fds == NULL)
		return LOS_EINVAL;
	if (pipe(fds) != 0) {
		fds[0] = fds[1] = -1;
		return LOS_ERR;
	}
	if (!_nonblock_cloexec(fds[0]) || !_nonblock_cloexec(fds[1])) {
		los_wake_close(fds);
		return LOS_ERR;
	}
	return LOS_OK;
}

int los_wake_signal(int fd)
{
	unsigned char one = 1;
	ssize_t n;

	if (fd < 0)
		return 0;
	do {
		n = write(fd, &one, 1);
	} while (n < 0 && errno == EINTR);
	/* EAGAIN: the pipe is full of wakes already, which is as good */
	return n == 1 || (n < 0 && errno == EAGAIN);
}

void los_wake_drain(int fd)
{
	unsigned char buf[128];

	for (;;) {
		ssize_t n = read(fd, buf, sizeof(buf));
		if (n > 0 || (n < 0 && errno == EINTR))
			continue;
		break;
	}
}

void los_wake_close(int fds[2])
{
	if (fds == NULL)
		return;
	if (fds[0] >= 0)
		close(fds[0]);
	if (fds[1] >= 0)
		close(fds[1]);
	fds[0] = fds[1] = -1;
}

/* ---- atomics (__sync: GCC 4.1+, also old uClibc toolchains) ---- */

int los_atomic_fetch_add_int(volatile int *p, int v)
{
	return __sync_fetch_and_add(p, v);
}

int los_atomic_cas_int(volatile int *p, int expected, int desired)
{
	return __sync_bool_compare_and_swap(p, expected, desired);
}
