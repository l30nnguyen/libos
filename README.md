# libos
Wrapper linux function to be same as RTOS for easy usage.

One OS layer (`los_*`) for Linux and RTOS, shared by several libraries.
Network layer (`lnwk_*`) and files come later.

| Area | Functions |
|---|---|
| thread | `los_thread_create/stop/stopping/sleep_ms/is_self/set_name` |
| mutex | `los_mutex_init/destroy/lock/trylock/timedlock/unlock`, `LOS_MUTEX_INITIALIZER` |
| time | `los_time_ms/time_us/sleep_ms` (monotonic) |
| random | `los_random`, `los_random_entropy_bits` |
| wake | `los_wake_open/signal/drain/close` (poll()-able) |
| atomics | `los_atomic_fetch_add_int`, `los_atomic_cas_int` |

Conventions: time in ms; results `LOS_OK` (0) or negative `LOS_E*`;
mutexes in caller memory with a static initializer; threads created and
stopped (stop joins, and wakes `los_thread_sleep_ms`); thread objects use the
caller's allocator (`los_alloc_t`) or the platform default.

## Ports

| `LOS_PORT` | Backend | Headers |
|---|---|---|
| `linux` | pthread, CLOCK_MONOTONIC, /dev/urandom, pipe (glibc, uClibc) | `include`, `port/linux` |
| `freertos` | FreeRTOS kernel, lwIP loopback UDP wake, `mbedtls_hardware_poll` | `include`, `port/rtos` |
| `none` | headers only: the firmware implements `los.h` | `include`, `port/rtos` |

The FreeRTOS port is tuned with macros (task creation, priority, stack
limits, critical sections, random source), see the top of
`port/freertos/los_freertos.c`, put in a header named by `LOS_CONFIG_FILE`.

## Build

```sh
cmake -S . -B build && cmake --build build && ./build/los_test   # Linux
cmake -S . -B build -DCMAKE_C_COMPILER=arm-linux-gcc              # cross
```

Libraries that use libos do not contain it: the application links one
`libos.a` (`-los`). Check `LOS_API_COMPATIBLE()` once at start-up.

`test/los_test.c` is the conformance test every port must pass (on RTOS
build it with `-DLOS_TEST_NO_MAIN` and call `los_test_run()`).
