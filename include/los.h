/*
 * los.h - OS layer of libos: threads, mutexes, time, random, wake channel,
 * atomics. One API for Linux and RTOS (FreeRTOS).
 *
 * Linux: port/linux (pthread). RTOS: port/freertos, or the firmware's own
 * implementation of these functions (build libos with LOS_PORT=none).
 * Types come from los_port.h (port/linux or port/rtos on the include path).
 *
 * Conventions:
 *   - time is in milliseconds (uint32_t for durations, uint64_t for clocks);
 *   - int results are LOS_OK (0) or a negative LOS_E* code;
 *   - small objects (mutexes) live in caller memory and have a static
 *     initializer; threads are created and stopped (stop joins);
 *   - every function may be called from any thread.
 */
#ifndef LOS_H
#define LOS_H

#include <stddef.h>
#include <stdint.h>
#include "los_port.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- version ----
 * LOS_API_VERSION is (major << 16) | minor of the headers a program was
 * built with; los_api_version() is the library's. Same major and a library
 * minor at least the header's means compatible (LOS_API_COMPATIBLE()).
 * Check it once at start-up: a program linking two libraries built against
 * different libos versions still gets only one libos. */
#define LOS_API_VERSION		0x00010001u
#define LOS_VERSION_STRING	"1.1.2"
unsigned los_api_version(void);
static inline int los_api_match(unsigned lib, unsigned hdr)
{
	return (lib >> 16) == (hdr >> 16) && (lib & 0xFFFFu) >= (hdr & 0xFFFFu);
}
#define LOS_API_COMPATIBLE()	los_api_match(los_api_version(), LOS_API_VERSION)

/* ---- results ---- */
#define LOS_OK		0
#define LOS_ERR		(-1)	/* other error */
#define LOS_ETIMEDOUT	(-2)
#define LOS_EBUSY	(-3)
#define LOS_ENOMEM	(-4)
#define LOS_EINVAL	(-5)
#define LOS_EAGAIN	(-6)	/* temporary failure, try later */
#define LOS_ENOTFOUND	(-7)
#define LOS_ECLOSED	(-8)	/* the peer closed the connection */

/* ---- memory for libos objects ----
 * Where a thread object is allocated. NULL means the platform default
 * (Linux: calloc/free; FreeRTOS: pvPortMalloc/vPortFree). The table must
 * stay valid until the thread is stopped. */
typedef struct {
	void *(*calloc)(size_t nmemb, size_t size);
	void (*free)(void *ptr);
} los_alloc_t;

/* ---- thread ---- */

#define LOS_THREAD_MAX_ARGS	16
#define LOS_THREAD_PRIO_DEFAULT	0

typedef struct los_thread los_thread_t;
typedef void (*los_thread_fn)(los_thread_t *th, int argc, void *argv[]);

/* Starts fn(th, argc, argv) on a new thread. argv (at most
 * LOS_THREAD_MAX_ARGS entries) is copied. stack_size is the stack the caller
 * asks for in bytes (0 = default); prio is LOS_THREAD_PRIO_DEFAULT or a
 * platform value. th is valid when fn starts. NULL on failure. */
los_thread_t *los_thread_create(const char *name, size_t stack_size, int prio,
		los_thread_fn fn, int argc, void *argv[], const los_alloc_t *alloc);

/* Asks the thread to stop, wakes it from los_thread_sleep_ms(), waits for fn
 * to return and frees it. Sets *th to NULL. Safe with *th == NULL. Called
 * from the thread itself it does not wait: it only marks the thread, which
 * is freed after fn returns. */
void los_thread_stop(los_thread_t **th);

/* Non-zero once los_thread_stop() was called (or th is NULL). */
int los_thread_stopping(los_thread_t *th);

/* Sleeps, returning early when the thread is asked to stop. */
void los_thread_sleep_ms(los_thread_t *th, uint32_t ms);

/* Non-zero when called from th itself. */
int los_thread_is_self(los_thread_t *th);

/* Renames the calling thread (th must be the calling thread). */
void los_thread_set_name(los_thread_t *th, const char *name);

/* ---- mutex (los_mutex_t comes from los_port.h) ----
 * LOS_MUTEX_INITIALIZER sets up a non-recursive mutex without
 * los_mutex_init(). */
int los_mutex_init(los_mutex_t *m, int recursive);
int los_mutex_destroy(los_mutex_t *m);
int los_mutex_lock(los_mutex_t *m);
/* LOS_EBUSY when another thread holds it. */
int los_mutex_trylock(los_mutex_t *m);
/* LOS_ETIMEDOUT when not taken within ms. */
int los_mutex_timedlock(los_mutex_t *m, uint32_t ms);
int los_mutex_unlock(los_mutex_t *m);

/* ---- time ---- */

/* Monotonic time (not affected by wall-clock changes). */
uint64_t los_time_ms(void);
/* Monotonic microseconds, as fine as the platform allows. */
uint64_t los_time_us(void);
void los_sleep_ms(uint32_t ms);

/* ---- random ---- */

/* Fills buf with cryptographically secure random bytes. */
int los_random(void *buf, size_t len);
/* Entropy the platform's random source holds, in bits. A hardware generator
 * may report a large constant. LOS_ERR when the platform cannot tell. */
int los_random_entropy_bits(unsigned *bits);

/* ---- wake channel ----
 * A poll()-able descriptor pair one thread uses to end another thread's poll
 * early (Linux: a pipe; lwIP: two connected UDP sockets on 127.0.0.1). A
 * wake may be lost where LOS_WAKE_RELIABLE is 0: never use it as the only
 * record of work. Both descriptors are non-blocking; fds[0] is polled. */
#ifndef LOS_WAKE_RELIABLE
#define LOS_WAKE_RELIABLE	0
#endif
int los_wake_open(int fds[2]);
/* 1 when the wake was sent (or one is already pending), else 0. */
int los_wake_signal(int fd);
void los_wake_drain(int fd);
void los_wake_close(int fds[2]);

/* ---- atomics on int ----
 * Return the value before the change. Ports where the CPU's exclusive
 * load/store does not work on the memory used (e.g. PSRAM) do them under a
 * short critical section. */
int los_atomic_fetch_add_int(volatile int *p, int v);
/* Sets *p to desired if it equals expected; non-zero when it did. */
int los_atomic_cas_int(volatile int *p, int expected, int desired);

#ifdef __cplusplus
}
#endif

#endif
