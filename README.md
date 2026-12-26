# libos
Wrapper linux function to be same as RTOS for easy usage.

One OS layer (`los_*`) and network layer (`lnwk_*`) for Linux and RTOS,
shared by several libraries. Files come later.

| Area | Functions |
|---|---|
| thread | `los_thread_create/stop/stopping/sleep_ms/is_self/set_name` |
| mutex | `los_mutex_init/destroy/lock/trylock/timedlock/unlock`, `LOS_MUTEX_INITIALIZER` |
| time | `los_time_ms/time_us/sleep_ms` (monotonic) |
| random | `los_random`, `los_random_entropy_bits` |
| wake | `los_wake_open/signal/drain/close` (poll()-able) |
| atomics | `los_atomic_fetch_add_int`, `los_atomic_cas_int` |
| network (`lnwk.h`) | `lnwk_close`, `lnwk_nonblock`, `lnwk_sock_error`, `lnwk_local_addrs`, `lnwk_resolve`, `lnwk_addr_str`, `lnwk_route_ip` |
| connect / listen | `lnwk_connect` (timeout), `lnwk_connect_to`, `lnwk_listen` |
| data | `lnwk_poll_read/write`, `lnwk_send_all`, `lnwk_recv`, `lnwk_recv_all` |
| options | `lnwk_nodelay`, `lnwk_keepalive`, `lnwk_buffers` |
| local IPC | `lnwk_ipc_listen/connect/cleanup` (unix socket; lwIP: TCP on 127.0.0.1) |

The network layer wraps what differs between Linux and lwIP, plus common
helpers (from the matrix_lite network code); the plain BSD socket calls stay
available. On lwIP it needs LWIP_SOCKET and LWIP_COMPAT_SOCKETS.

Conventions: time in ms; results `LOS_OK` (0) or negative `LOS_E*`;
mutexes in caller memory with a static initializer; threads created and
stopped (stop joins, and wakes `los_thread_sleep_ms`); thread objects use the
caller's allocator (`los_alloc_t`) or the platform default.

## Ports

| `LOS_PORT` | Backend | Headers |
|---|---|---|
| `linux` | pthread, CLOCK_MONOTONIC, /dev/urandom, pipe (glibc, uClibc) | `include`, `port/linux` |
| `freertos` | FreeRTOS kernel, lwIP (wake channel, `port/lwip` network), the board's hardware RNG via `LOS_RANDOM_FILL` | `include`, `port/rtos` |
| `none` | headers only: the firmware implements `los.h` | `include`, `port/rtos` |

The FreeRTOS port is tuned with macros (task creation, priority, stack
limits, critical sections, random source), see the top of
`port/freertos/los_freertos.c`, put in a header named by `LOS_CONFIG_FILE`.

The FreeRTOS port needs at least `LOS_RANDOM_FILL` in `LOS_CONFIG_FILE`,
for example with a firmware that provides mbedTLS's hardware entropy hook:

```c
int mbedtls_hardware_poll(void *data, unsigned char *out, size_t len, size_t *olen);
static inline int my_random_fill(void *buf, size_t len)
{
	unsigned char *p = buf;
	while (len > 0) {
		size_t got = 0;
		if (mbedtls_hardware_poll(NULL, p, len, &got) != 0 || got == 0 || got > len)
			return -1;
		p += got;
		len -= got;
	}
	return 0;
}
#define LOS_RANDOM_FILL(buf, len)	my_random_fill((buf), (len))
```

## Build

```sh
cmake -S . -B build && cmake --build build && ./build/los_test   # Linux
cmake -S . -B build -DCMAKE_C_COMPILER=arm-linux-gcc              # cross
```

Libraries that use libos do not contain it: the application links one
`libos.a` (`-los`). Check `LOS_API_COMPATIBLE()` once at start-up.

`test/los_test.c` and `test/lnwk_test.c` are the conformance tests every
port must pass (on RTOS build them with `-DLOS_TEST_NO_MAIN` /
`-DLNWK_TEST_NO_MAIN` and call `los_test_run()` / `lnwk_test_run()`).
