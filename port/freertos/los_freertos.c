/* los.h on FreeRTOS (kernel API), with lwIP for the wake channel.
 *
 * Settings: define them on the compiler command line, or in a header named
 * by LOS_CONFIG_FILE (-DLOS_CONFIG_FILE='"my_los_config.h"'):
 *   LOS_TASK_CREATE(fn, name, depth, arg, prio, task)   default xTaskCreate
 *                       (e.g. to put task stacks in external RAM)
 *   LOS_FREERTOS_PRIO   priority for LOS_THREAD_PRIO_DEFAULT
 *   LOS_STACK_MIN / LOS_STACK_MAX   task stack clamp in bytes
 *   LOS_CRITICAL_ENTER() / LOS_CRITICAL_EXIT()   guards lazy mutex creation;
 *                       must exclude all cores on SMP
 *   LOS_ATOMIC_ENTER(f) / LOS_ATOMIC_EXIT(f)     critical section for the
 *                       atomics (f: a uint32_t for saved interrupt flags)
 *   LOS_RANDOM_FILL(buf, len)   0 on success; default mbedtls_hardware_poll
 *   LOS_RANDOM_ENTROPY_BITS     bits reported for the hardware generator
 *   LOS_TIME_US()       microsecond clock; default from the tick count
 *   LOS_NO_LWIP         build without the lwIP wake channel
 * Thread objects come from pvPortMalloc unless los_thread_create gets an
 * allocator; kernel objects (tasks, semaphores) from the FreeRTOS heap.
 */
#include <stdio.h>
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"
#include "los.h"
#ifdef LOS_CONFIG_FILE
#include LOS_CONFIG_FILE	/* after FreeRTOS.h: may use its types */
#endif

#ifndef LOS_TASK_CREATE
#define LOS_TASK_CREATE		xTaskCreate
#endif
#ifndef LOS_CRITICAL_ENTER
#define LOS_CRITICAL_ENTER()	vTaskSuspendAll()
#define LOS_CRITICAL_EXIT()	(void)xTaskResumeAll()
#endif
#ifndef LOS_ATOMIC_ENTER
#define LOS_ATOMIC_ENTER(f)	do { (void)(f); taskENTER_CRITICAL(); } while (0)
#define LOS_ATOMIC_EXIT(f)	taskEXIT_CRITICAL()
#endif
#ifndef LOS_FREERTOS_PRIO
#define LOS_FREERTOS_PRIO	(tskIDLE_PRIORITY + 1)
#endif
#ifndef LOS_STACK_MAX
#define LOS_STACK_MAX		(56 * 1024)
#endif
#ifndef LOS_STACK_MIN
#define LOS_STACK_MIN		(4 * 1024)
#endif
#ifndef LOS_RANDOM_FILL
int mbedtls_hardware_poll(void *data, unsigned char *output, size_t len, size_t *olen);
static int _random_fill(unsigned char *p, size_t len)
{
	while (len > 0) {
		size_t got = 0;
		if (mbedtls_hardware_poll(NULL, p, len, &got) != 0 || got == 0 || got > len)
			return -1;
		p += got;
		len -= got;
	}
	return 0;
}
#define LOS_RANDOM_FILL(buf, len)	_random_fill((unsigned char *)(buf), (len))
#endif
#ifndef LOS_RANDOM_ENTROPY_BITS
#define LOS_RANDOM_ENTROPY_BITS	256u
#endif

unsigned los_api_version(void)
{
	return LOS_API_VERSION;
}

/* ---- thread ---- */

struct los_thread {
	TaskHandle_t task;
	SemaphoreHandle_t wake;		/* given by stop: ends a sleep early */
	SemaphoreHandle_t joined;	/* given when fn returned */
	volatile int stop;
	int self_free;			/* stopped from its own task: free on return */
	void (*free)(void *ptr);
	los_thread_fn fn;
	int argc;
	void *argv[LOS_THREAD_MAX_ARGS];
	char name[16];
};

/* Guards thread handle exchange and the tick wrap counter. */
static los_mutex_t s_lock = LOS_MUTEX_INITIALIZER;

static TickType_t _ticks(uint32_t ms)
{
	uint64_t t = ((uint64_t)ms * configTICK_RATE_HZ + 999) / 1000;

	return t >= portMAX_DELAY ? portMAX_DELAY - 1 : (TickType_t)t;
}

static SemaphoreHandle_t _mutex_get(los_mutex_t *m)
{
	void *h = m->h;
	void *n;

	if (h != NULL)
		return h;
	n = m->rec ? xSemaphoreCreateRecursiveMutex() : xSemaphoreCreateMutex();
	if (n == NULL)
		return NULL;
	LOS_CRITICAL_ENTER();
	if (m->h == NULL) {
		m->h = n;
		n = NULL;
	}
	h = m->h;
	LOS_CRITICAL_EXIT();
	if (n != NULL)
		vSemaphoreDelete(n);	/* another task created it first */
	return h;
}

static void *_calloc(size_t nmemb, size_t size)
{
	void *p;

	if (size && nmemb > (size_t)-1 / size)
		return NULL;
	p = pvPortMalloc(nmemb * size);
	if (p != NULL)
		memset(p, 0, nmemb * size);
	return p;
}

static void _free(void *p)
{
	vPortFree(p);
}

static void _thread_free(los_thread_t *th)
{
	if (th->joined)
		vSemaphoreDelete(th->joined);
	if (th->wake)
		vSemaphoreDelete(th->wake);
	th->free(th);
}

static void _thread_main(void *arg)
{
	los_thread_t *th = arg;
	int self_free;

	th->task = xTaskGetCurrentTaskHandle();	/* on SMP this may run before create returns */
	th->fn(th, th->argc, th->argv);
	los_mutex_lock(&s_lock);
	self_free = th->self_free;
	los_mutex_unlock(&s_lock);
	if (self_free)
		_thread_free(th);
	else
		xSemaphoreGive(th->joined);	/* th is not touched after this */
	vTaskDelete(NULL);
}

los_thread_t *los_thread_create(const char *name, size_t stack_size, int prio,
		los_thread_fn fn, int argc, void *argv[], const los_alloc_t *alloc)
{
	los_thread_t *th;

	if (fn == NULL || argc < 0 || argc > LOS_THREAD_MAX_ARGS || (argc > 0 && argv == NULL))
		return NULL;
	th = alloc ? alloc->calloc(1, sizeof(*th)) : _calloc(1, sizeof(*th));
	if (th == NULL)
		return NULL;
	th->free = alloc ? alloc->free : _free;
	th->fn = fn;
	th->argc = argc;
	if (argc > 0)
		memcpy(th->argv, argv, sizeof(void *) * (size_t)argc);
	snprintf(th->name, sizeof(th->name), "%s", name ? name : "los_thread");
	th->wake = xSemaphoreCreateBinary();
	th->joined = xSemaphoreCreateBinary();
	if (th->wake == NULL || th->joined == NULL)
		goto fail;
	if (stack_size < LOS_STACK_MIN)
		stack_size = LOS_STACK_MIN;
	if (stack_size > LOS_STACK_MAX)
		stack_size = LOS_STACK_MAX;
	if (LOS_TASK_CREATE(_thread_main, th->name, (configSTACK_DEPTH_TYPE)(stack_size / sizeof(StackType_t)), th,
			prio > 0 ? (UBaseType_t)prio : LOS_FREERTOS_PRIO, &th->task) != pdPASS)
		goto fail;
	return th;
fail:
	_thread_free(th);
	return NULL;
}

void los_thread_stop(los_thread_t **pth)
{
	los_thread_t *th;

	if (pth == NULL)
		return;
	/* a task may stop itself while another task stops it: only the caller
	 * that takes the handle handles it, the other returns */
	los_mutex_lock(&s_lock);
	th = *pth;
	*pth = NULL;
	if (th != NULL) {
		th->stop = 1;
		if (th->task == xTaskGetCurrentTaskHandle()) {
			/* cannot join itself: the task frees its object on return */
			th->self_free = 1;
			th = NULL;
		}
	}
	los_mutex_unlock(&s_lock);
	if (th == NULL)
		return;
	xSemaphoreGive(th->wake);
	xSemaphoreTake(th->joined, portMAX_DELAY);
	_thread_free(th);
}

int los_thread_stopping(los_thread_t *th)
{
	return th == NULL || th->stop;
}

void los_thread_sleep_ms(los_thread_t *th, uint32_t ms)
{
	TimeOut_t to;
	TickType_t left = _ticks(ms);

	if (th == NULL) {
		los_sleep_ms(ms);
		return;
	}
	vTaskSetTimeOutState(&to);
	while (!th->stop) {
		if (xSemaphoreTake(th->wake, left) == pdTRUE)
			continue;	/* re-check stop */
		if (xTaskCheckForTimeOut(&to, &left) != pdFALSE)
			break;
	}
}

int los_thread_is_self(los_thread_t *th)
{
	return th != NULL && th->task == xTaskGetCurrentTaskHandle();
}

void los_thread_set_name(los_thread_t *th, const char *name)
{
	/* FreeRTOS task names are fixed at creation: kept for debugging only */
	if (th == NULL || name == NULL)
		return;
	snprintf(th->name, sizeof(th->name), "%s", name);
}

/* ---- mutex ---- */

int los_mutex_init(los_mutex_t *m, int recursive)
{
	m->h = NULL;
	m->rec = recursive;
	return _mutex_get(m) ? LOS_OK : LOS_ENOMEM;
}

int los_mutex_destroy(los_mutex_t *m)
{
	void *h = m->h;

	m->h = NULL;
	if (h != NULL)
		vSemaphoreDelete(h);
	return LOS_OK;
}

static int _take(los_mutex_t *m, TickType_t t)
{
	SemaphoreHandle_t h = _mutex_get(m);
	BaseType_t ok;

	if (h == NULL)
		return LOS_ENOMEM;
	ok = m->rec ? xSemaphoreTakeRecursive(h, t) : xSemaphoreTake(h, t);
	return ok == pdTRUE ? LOS_OK : LOS_ETIMEDOUT;
}

int los_mutex_lock(los_mutex_t *m)
{
	return _take(m, portMAX_DELAY);
}

int los_mutex_trylock(los_mutex_t *m)
{
	int r = _take(m, 0);

	return r == LOS_ETIMEDOUT ? LOS_EBUSY : r;
}

int los_mutex_timedlock(los_mutex_t *m, uint32_t ms)
{
	return _take(m, ms == UINT32_MAX ? portMAX_DELAY : _ticks(ms));
}

int los_mutex_unlock(los_mutex_t *m)
{
	SemaphoreHandle_t h = m->h;
	BaseType_t ok;

	if (h == NULL)
		return LOS_EINVAL;
	ok = m->rec ? xSemaphoreGiveRecursive(h) : xSemaphoreGive(h);
	return ok == pdTRUE ? LOS_OK : LOS_ERR;
}

/* ---- time ---- */

static uint64_t _ticks64(void)
{
	static TickType_t last;
	static uint64_t high;	/* ticks lost to TickType_t wrap-around */
	uint64_t t;

	if (sizeof(TickType_t) >= sizeof(uint64_t))
		return (uint64_t)xTaskGetTickCount();
	los_mutex_lock(&s_lock);
	t = xTaskGetTickCount();
	if (t < last)
		high += (uint64_t)(TickType_t)-1 + 1;
	last = (TickType_t)t;
	t += high;
	los_mutex_unlock(&s_lock);
	return t;
}

uint64_t los_time_ms(void)
{
	return _ticks64() * 1000u / configTICK_RATE_HZ;
}

uint64_t los_time_us(void)
{
#ifdef LOS_TIME_US
	return LOS_TIME_US();
#else
	return _ticks64() * 1000000u / configTICK_RATE_HZ;
#endif
}

void los_sleep_ms(uint32_t ms)
{
	vTaskDelay(_ticks(ms));
}

/* ---- random ---- */

int los_random(void *buf, size_t len)
{
	return LOS_RANDOM_FILL(buf, len) == 0 ? LOS_OK : LOS_ERR;
}

int los_random_entropy_bits(unsigned *bits)
{
	if (bits == NULL)
		return LOS_EINVAL;
	*bits = LOS_RANDOM_ENTROPY_BITS;
	return LOS_OK;
}

/* ---- atomics ---- */

int los_atomic_fetch_add_int(volatile int *p, int v)
{
	uint32_t f = 0;
	int old;

	LOS_ATOMIC_ENTER(f);
	old = *p;
	*p = old + v;
	LOS_ATOMIC_EXIT(f);
	return old;
}

int los_atomic_cas_int(volatile int *p, int expected, int desired)
{
	uint32_t f = 0;
	int same;

	LOS_ATOMIC_ENTER(f);
	same = *p == expected;
	if (same)
		*p = desired;
	LOS_ATOMIC_EXIT(f);
	return same;
}

/* ---- wake channel: connected UDP pair on lwIP loopback ---- */

#ifndef LOS_NO_LWIP
#include "lwip/sockets.h"

static int _loopback_udp(struct sockaddr_in *a)
{
	socklen_t len = sizeof(*a);
	int fd = lwip_socket(AF_INET, SOCK_DGRAM, 0);

	if (fd < 0)
		return -1;
	memset(a, 0, sizeof(*a));
	a->sin_family = AF_INET;
	a->sin_addr.s_addr = PP_HTONL(INADDR_LOOPBACK);
	if (lwip_bind(fd, (struct sockaddr *)a, sizeof(*a)) != 0 ||
	    lwip_getsockname(fd, (struct sockaddr *)a, &len) != 0 ||
	    lwip_fcntl(fd, F_SETFL, lwip_fcntl(fd, F_GETFL, 0) | O_NONBLOCK) != 0) {
		lwip_close(fd);
		return -1;
	}
	return fd;
}

int los_wake_open(int fds[2])
{
	struct sockaddr_in a, b;

	if (fds == NULL)
		return LOS_EINVAL;
	fds[0] = _loopback_udp(&a);
	fds[1] = _loopback_udp(&b);
	if (fds[0] < 0 || fds[1] < 0 ||
	    lwip_connect(fds[0], (struct sockaddr *)&b, sizeof(b)) != 0 ||
	    lwip_connect(fds[1], (struct sockaddr *)&a, sizeof(a)) != 0) {
		los_wake_close(fds);
		return LOS_ERR;
	}
	return LOS_OK;
}

int los_wake_signal(int fd)
{
	unsigned char one = 1;

	if (fd < 0)
		return 0;
	return lwip_send(fd, &one, 1, 0) == 1;
}

void los_wake_drain(int fd)
{
	unsigned char buf[16];

	while (lwip_recv(fd, buf, sizeof(buf), 0) > 0)
		;
}

void los_wake_close(int fds[2])
{
	if (fds == NULL)
		return;
	if (fds[0] >= 0)
		lwip_close(fds[0]);
	if (fds[1] >= 0)
		lwip_close(fds[1]);
	fds[0] = fds[1] = -1;
}
#endif
